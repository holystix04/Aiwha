#include <atomic>
#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <map>
#include "PortGfx.h"
#include "HardwareShaderMsl.h"

using namespace port::gfx;

@interface PortWindowDelegate : NSObject <NSWindowDelegate>
@end

std::atomic<bool> GWindowFullscreen{false};

@implementation PortWindowDelegate
- (BOOL)windowShouldClose:(NSWindow*)sender
{
    // the app delegate turns this into a request the game thread acts on
    [NSApp terminate:nil];
    return NO;
}
- (void)windowDidEnterFullScreen:(NSNotification*)notification
{
    GWindowFullscreen = true;
}
- (void)windowDidExitFullScreen:(NSNotification*)notification
{
    GWindowFullscreen = false;
}
@end

extern bool GMetalDumpRequest;

namespace {

const char* const GShaderSource = R"(
#include <metal_stdlib>
using namespace metal;
struct FU { float alphaRef; int hasTex; int hasLightmap; int modulate2x; int combineOp; int alphaOp; int invertMask; int hasMask; float combineScale;
    float fogStart; float fogEnd; int useFog; float4 fogColor; int selfIllum; int emissiveOp; int hasEmissive; int hasEmissive2; int projFB; int projBase; int hasGradient; int hasBase; int combineLight; int terrainWeight; int hasDetail; int opacityMode; int combineSwap; int maskSource; float maskConstant; int particleMode;
    int hasDEnv; int dEnvCube; int dEnvOp; int hasBump; float bumpScale; int bumpLuma; float lumaScale; float lumaOffset;
    int hasSEnv; int sEnvCube; int sOp; float sBumpScale; float sLumaScale; float sLumaOffset; int hasSMask; int sMaskFromBase; int sMaskInvert; int hasOuter; int modifier; int baseCube; int projFades; float opacityConstant; int pad0; int pad1;
    float4 color1; float4 color2; float4 emissive1; float4 emissive2; float4 modifierColor; };
struct VOut { float4 pos [[position]]; float4 color; float2 uv; float2 uv2; float2 uvB; float2 uvM; float2 uvE; float2 uvEM; float2 uvE2; float2 uvX; float viewW; float3 proj; float2 grad; float atten; float2 uvD; float2 uvO; float3 env; float2 uvBump; float3 senv; float2 uvSM; };
struct VU { float4x4 m; float4 tint; float4 uvU; float4 uvV; float4 bU; float4 bV; float4 mU; float4 mV; float4 eU; float4 eV; float4 emU; float4 emV; float4 e2U; float4 e2V; float4 dU; float4 dV; float4 oU; float4 oV; float4 bmU; float4 bmV; float4 smU; float4 smV; float4 xU; float4 xV; };
// the fixed function vertex work. flags0: colour source, lit, static add, lights. flags1: terrain, projector mode,
// projector fade. flags2: diffuse, specular and coordinate generators, coordinate split.
struct WU { float4x4 l2w; float4x4 l2c; float4x4 c2w; float4 eye; float4 gcolor; float4 amb; int4 flags0; int4 flags1; int4 flags2;
    float4 terrain[2]; float4 proj[6]; float4 gen[12]; float4 lights[80]; };
// where each input sits: type (0 none, 1 float2, 2 float3, 3 bgra bytes), stream, offset, stride
struct AD { int type; int stream; int offset; int stride; };
static device const uchar* at(constant AD& a, uint vid, device const uchar* s0, device const uchar* s1, device const uchar* s2, device const uchar* s3,
    device const uchar* s4, device const uchar* s5, device const uchar* s6, device const uchar* s7)
{
    device const uchar* b = s0;
    switch (a.stream)
    {
    case 1: b = s1; break;
    case 2: b = s2; break;
    case 3: b = s3; break;
    case 4: b = s4; break;
    case 5: b = s5; break;
    case 6: b = s6; break;
    case 7: b = s7; break;
    default: break;
    }
    return b + vid * uint(a.stride) + uint(a.offset);
}
static float3 safeNormal(float3 v) { const float l = dot(v, v); return l < 1e-8 ? float3(0.0) : v * rsqrt(l); }
// a generated env vector: flags (normal, world, sphere), then the matrix's columns
static float3 gen(constant WU& w, int i, float3 n, float3 r)
{
    const float4 f = w.gen[i * 4];
    float3 v = mix(r, n, f.x);
    v = mix(v, (w.c2w * float4(v, 0.0)).xyz, f.y);
    v = float3(dot(v, w.gen[i * 4 + 1].xyz), dot(v, w.gen[i * 4 + 2].xyz), dot(v, w.gen[i * 4 + 3].xyz));
    return mix(v, float3(0.5 * v.x + 0.5, 0.5 - 0.5 * v.y, 0.0), f.z);
}
vertex VOut vs(uint vid [[vertex_id]], constant VU& u [[buffer(1)]], constant WU& w [[buffer(2)]], constant AD* ad [[buffer(3)]],
    device const uchar* s0 [[buffer(4)]], device const uchar* s1 [[buffer(5)]], device const uchar* s2 [[buffer(6)]], device const uchar* s3 [[buffer(7)]],
    device const uchar* s4 [[buffer(8)]], device const uchar* s5 [[buffer(9)]], device const uchar* s6 [[buffer(10)]], device const uchar* s7 [[buffer(11)]])
{
#define FETCH(i) at(ad[i], vid, s0, s1, s2, s3, s4, s5, s6, s7)
#define F2(i) float2(((device const float*)FETCH(i))[0], ((device const float*)FETCH(i))[1])
#define F3(i) float3(((device const float*)FETCH(i))[0], ((device const float*)FETCH(i))[1], ((device const float*)FETCH(i))[2])
#define BGRA(i) unpack_unorm4x8_to_float(*(device const uint*)FETCH(i)).zyxw
    const float4 local = float4(ad[0].type ? F3(0) : float3(0.0), 1.0);
    const float4 normal = float4(ad[1].type ? F3(1) : float3(0.0, 0.0, 1.0), 0.0);
    VOut o;
    o.pos = u.m * local;

    float4 c = float4(1.0);
    if (w.flags0.x == 1 && ad[2].type)
        c = BGRA(2);
    else if (w.flags0.x == 2 && ad[3].type)
        c = float4(BGRA(3).rgb, 1.0);
    else if (w.flags0.x == 3)
        c = w.gcolor;
    else if (w.flags0.x == 4 && ad[2].type)
        c = float4(1.0, 1.0, 1.0, BGRA(2).a);
    if (w.flags0.y)
    {
        const float3 wpos = (w.l2w * local).xyz;
        const float3 wn = safeNormal((w.l2w * normal).xyz);
        float3 sum = w.amb.rgb;
        if (w.flags0.z)
            sum += c.rgb;
        for (int i = 0; i < w.flags0.w; i++)
        {
            const float4 lp = w.lights[i * 5], ld = w.lights[i * 5 + 1], ls = w.lights[i * 5 + 2], lc = w.lights[i * 5 + 3], la = w.lights[i * 5 + 4];
            float a = 0.0;
            if (lp.w == 2.0)
                a = max(0.0, -dot(ld.xyz, wn)) * 1.75;
            else if (lp.w != 0.0)
            {
                const float3 l = lp.xyz - wpos;
                const float d = length(l);
                if (d < ld.w && d > 0.0)
                    a = max(0.0, dot(l, wn) / d) / (la.x + la.y * d + la.z * d * d);
                // the d3d spot factor, with falloff 1
                if (lp.w == 4.0 && a > 0.0)
                {
                    const float rho = -dot(l, ls.xyz) / d;
                    a *= rho <= lc.w ? 0.0 : (rho < ls.w ? (rho - lc.w) / (ls.w - lc.w) : 1.0);
                }
            }
            sum += lc.rgb * a;
        }
        c.rgb = min(sum, float3(1.0));
    }
    o.color = c * u.tint;

    float2 uv = ad[4].type ? F2(4) : float2(0.0);
    float2 uv2 = ad[5].type ? F2(5) : float2(0.0);
    if (w.flags1.x)
    {
        uv2 = uv;
        uv = float2(dot(local, w.terrain[0]), dot(local, w.terrain[1]));
    }
    float3 proj = float3(0.0);
    float2 grad = float2(0.0);
    float atten = 1.0;
    if (w.flags1.y == 1 && ad[6].type)
    {
        proj = F3(6);
        uv = uv2;
    }
    else if (w.flags1.y == 2)
    {
        proj = float3(dot(local, w.proj[0]), dot(local, w.proj[1]), dot(local, w.proj[2]));
        grad = float2(dot(local, w.proj[3]), dot(local, w.proj[4]));
        if (w.flags1.z)
            atten = max(0.0, -dot(safeNormal((w.l2w * normal).xyz), w.proj[5].xyz));
    }
    const float3 cpos = (w.l2c * local).xyz;
    const float3 cn = safeNormal((w.l2c * normal).xyz);
    const float3 inc = safeNormal(cpos);
    const float3 crefl = inc - cn * (2.0 * dot(inc, cn));
    o.env = w.flags2.x ? gen(w, 0, cn, crefl) : float3(0.5, 0.5, 0.0);
    o.senv = w.flags2.y ? gen(w, 1, cn, crefl) : float3(0.5, 0.5, 0.0);
    if (w.flags2.z)
        uv = gen(w, 2, cn, crefl).xy;

    const float3 t = float3(uv, 1.0);
    const float3 tBase = (w.flags2.w & 1) ? float3(uv2, 1.0) : t;
    const float3 tSecond = (w.flags2.w & 2) ? float3(uv2, 1.0) : t;
    const float3 tOuter = (w.flags2.w & 4) ? float3(uv2, 1.0) : t;
    o.uv = float2(dot(tBase, u.uvU.xyz), dot(tBase, u.uvV.xyz));
    o.uvB = float2(dot(tSecond, u.bU.xyz), dot(tSecond, u.bV.xyz));
    o.uvM = float2(dot(t, u.mU.xyz), dot(t, u.mV.xyz));
    o.uvE = float2(dot(t, u.eU.xyz), dot(t, u.eV.xyz));
    o.uvEM = float2(dot(t, u.emU.xyz), dot(t, u.emV.xyz));
    o.uvE2 = float2(dot(t, u.e2U.xyz), dot(t, u.e2V.xyz));
    o.uvD = float2(dot(t, u.dU.xyz), dot(t, u.dV.xyz));
    o.uvO = float2(dot(t, u.oU.xyz), dot(t, u.oV.xyz));
    o.uvBump = float2(dot(t, u.bmU.xyz), dot(t, u.bmV.xyz));
    o.uvSM = float2(dot(t, u.smU.xyz), dot(t, u.smV.xyz));
    o.uvX = float2(dot(tOuter, u.xU.xyz), dot(tOuter, u.xV.xyz));
    o.viewW = o.pos.w;
    o.uv2 = uv2;
    // modifiers apply before the per pixel divide, so they scale the homogeneous coordinate
    o.proj = float3(dot(proj, u.uvU.xyz), dot(proj, u.uvV.xyz), proj.z);
    o.grad = grad;
    o.atten = atten;
    return o;
#undef FETCH
#undef F2
#undef F3
#undef BGRA
}
// a combiner's colour operation. m is its mask; a colour whose alpha scales the other is b for the last one
static float3 combine(int op, float4 a, float4 b, float m)
{
    switch (op)
    {
    case 1: return b.rgb;
    case 2: return a.rgb * b.rgb;
    case 3: return a.rgb + b.rgb;
    case 4: return b.rgb - a.rgb;
    case 5: return mix(a.rgb, b.rgb, m);
    case 6: return b.rgb + a.rgb * b.a;
    default: return a.rgb;
    }
}
fragment float4 fs(VOut i [[stage_in]], constant FU& u [[buffer(0)]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]],
    texture2d<float> lm [[texture(1)]], sampler ls [[sampler(1)]],
    texture2d<float> t2 [[texture(2)]], sampler s2 [[sampler(2)]],
    texture2d<float> mt [[texture(3)]], sampler ms [[sampler(3)]],
    texture2d<float> et [[texture(4)]], sampler es [[sampler(4)]],
    texture2d<float> emt [[texture(5)]], sampler ems [[sampler(5)]],
    texture2d<float> et2 [[texture(6)]], texture2d<float> xt [[texture(7)]],
    texture2d<float> gt [[texture(8)]], sampler gs [[sampler(8)]],
    texture2d<float> dt [[texture(10)]], sampler ds [[sampler(10)]],
    texture2d<float> ot [[texture(11)]], sampler os [[sampler(11)]],
    texture2d<float> det [[texture(12)]], sampler des [[sampler(12)]],
    texturecube<float> dct [[texture(13)]], sampler dcs [[sampler(13)]],
    texture2d<float> bt [[texture(14)]], sampler bs [[sampler(14)]],
    texture2d<float> sst [[texture(15)]], texturecube<float> sct [[texture(16)]], texture2d<float> smt [[texture(17)]])
{
    if (u.projFB >= 0)
    {
        const float4 p = t.sample(s, i.proj.xy / i.proj.z);
        float3 rgb = p.rgb;
        float alpha = p.a;
        if (u.hasBase)
        {
            const float4 b = t2.sample(s2, i.uvB);
            switch (u.projBase)
            {
            case 1: rgb = p.rgb * b.rgb * 2.0; break;
            case 2: rgb = mix(b.rgb, p.rgb, p.a); break;
            case 4: rgb = p.rgb * b.rgb * 4.0; break;
            default: break;
            }
        }
        // each fade is a stage of its own, by an alpha: the vertex's (a static projector's), the gradient's, that of
        // the surface under it, and the angle to the surface
        float4 fade = float4(i.color.a, u.hasGradient != 0 ? gt.sample(gs, i.grad).a : 1.0, u.opacityMode == 1 ? ot.sample(os, i.uvO).a : 1.0, i.atten);
        for (int k = 0; k < 4; k++)
        {
            if (u.projFB == 2)
                alpha *= fade[k];
            else if (u.projFB == 3)
                rgb *= fade[k];
            else if (u.projFB != 4)
                rgb = mix(float3(0.5), rgb, fade[k]);
            else if ((u.projFades & (1 << k)) != 0)
                rgb = clamp(rgb * fade[k] * 2.0, 0.0, 1.0);
        }
        float4 out = float4(rgb, alpha);
        if (u.useFog)
            out.rgb = mix(u.fogColor.rgb, out.rgb, clamp((u.fogEnd - i.viewW) / max(u.fogEnd - u.fogStart, 0.001), 0.0, 1.0));
        if (u.alphaRef >= 0.0 && out.a <= u.alphaRef)
            discard_fragment();
        return out;
    }
    // the driver's texture stages in its order (d3ddrv 0x1000a310, 0x10013360, 0x100114e0): each one ends at one
    float4 light = i.color;
    if (u.modulate2x == 1)
        light.rgb *= 2.0;
    float4 c;
    if (u.combineOp >= 0)
    {
        float4 a = u.color1, b = u.color2;
        if (u.hasTex != 0)
            a *= u.baseCube != 0 ? dct.sample(dcs, i.env) : t.sample(s, i.uv);
        if (u.hasBase != 0)
            b *= t2.sample(s2, i.uvB);
        // the first input through the stages is the current colour, whose alpha the mask may be
        float4 first = u.combineSwap != 0 ? b : a;
        if (u.maskSource == 3 && u.invertMask != 0)
            first.a = 1.0 - first.a;
        if (u.combineLight == 1)
            first = saturate(first * light);
        if (u.combineSwap != 0)
            b = first;
        else
            a = first;
        float m = u.maskSource == 1 ? i.color.a : u.maskSource == 2 ? u.maskConstant : first.a;
        if (u.maskSource == 0)
        {
            m = u.hasMask != 0 ? mt.sample(ms, i.uvM).a : 1.0;
            if (u.invertMask != 0)
                m = 1.0 - m;
        }
        c.rgb = combine(u.combineOp, a, b, m) * u.combineScale;
        switch (u.alphaOp)
        {
        case 1: c.a = a.a * b.a; break;
        case 2: c.a = a.a + b.a; break;
        case 3: c.a = a.a; break;
        case 4: c.a = b.a; break;
        case 5: c.a = mix(a.a, b.a, m); break;
        default: c.a = m; break;
        }
        c = saturate(c);
        if (u.hasOuter != 0)
            c *= xt.sample(s2, i.uvX);
        if (u.combineLight == 0)
            c.rgb *= light.rgb;
    }
    else if (u.hasTex != 0)
    {
        c = u.baseCube != 0 ? dct.sample(dcs, i.env) : t.sample(s, i.uv);
        if (u.particleMode == 2)
        {
            c = mix(c, t.sample(s, i.uv2), i.color.a);
            light.a = 1.0;
        }
        else if (u.particleMode == 1)
        {
            c = mix(i.color, c, i.color.a);
            light = float4(float3(u.modulate2x == 1 ? 2.0 : 1.0), 1.0);
        }
        else if (u.sMaskFromBase == 2)
            light.a = c.a;
        c *= light;
    }
    else
        c = light;
    c = saturate(c);
    if (u.terrainWeight != 0 && u.hasMask != 0)
    {
        float w = mt.sample(ms, i.uv2).a;
        if (u.terrainWeight == 1)
            c.rgb *= w;
        else
            c.a = u.terrainWeight == 4 ? t.sample(s, i.uv).a * w : w;
    }
    if (u.hasLightmap != 0)
        c.rgb *= lm.sample(ls, i.uv2).rgb * (u.modulate2x == 2 ? 2.0 : 1.0);
    c = saturate(c);
    // a shader's opacity replaces the alpha
    if (u.opacityMode == 1)
        c.a = ot.sample(os, i.uvO).a;
    else if (u.opacityMode == 2)
        c.a = u.opacityConstant;
    else if (u.opacityMode == 3)
        c.a = i.color.a;
    if (u.modifier == 1)
        c = saturate(c * u.modifierColor);
    // a masked self illumination: over the colour here, or a pass of its own, which the stages after this one are in
    float4 under = c;
    if (u.selfIllum != 0)
    {
        float4 e = u.emissive1, e2 = u.emissive2;
        if (u.hasEmissive != 0)
            e *= et.sample(es, i.uvE);
        if (u.hasEmissive2 != 0)
            e2 *= et2.sample(es, i.uvE2);
        c = saturate(float4(combine(u.emissiveOp, e, e2, e.a), emt.sample(ems, i.uvEM).a));
        if (u.selfIllum == 1)
            c.rgb = mix(under.rgb, c.rgb, c.a);
    }
    if (u.hasDetail != 0)
        c.rgb = clamp(c.rgb * dt.sample(ds, i.uvD).rgb * 2.0, 0.0, 1.0);
    if (u.hasDEnv != 0)
    {
        // a bump map moves the env map's coordinates by its signed (du, dv) and scales it by its luminance
        float4 b = u.hasBump != 0 ? bt.sample(bs, i.uvBump) : float4(0.0, 0.0, 0.0, 1.0);
        float3 e = u.dEnvCube != 0 ? dct.sample(dcs, i.env).rgb : det.sample(des, i.env.xy + b.rg * u.bumpScale).rgb;
        if (u.bumpLuma != 0)
            e *= clamp(b.a * u.lumaScale + u.lumaOffset, 0.0, 1.0);
        c.rgb = clamp(u.dEnvOp == 1 ? c.rgb + e : c.rgb * e * 2.0, 0.0, 1.0);
    }
    if (u.hasSEnv != 0)
    {
        float4 b = u.hasBump != 0 ? bt.sample(bs, i.uvBump) : float4(0.0, 0.0, 0.0, 1.0);
        float3 e = u.sEnvCube != 0 ? sct.sample(dcs, i.senv).rgb : sst.sample(des, i.senv.xy + b.rg * u.sBumpScale).rgb;
        if (u.hasBump != 0)
            e *= clamp(b.a * u.sLumaScale + u.sLumaOffset, 0.0, 1.0);
        if (u.sOp == 0)
            e *= i.color.rgb;
        else if (u.sOp == 3)
            e *= i.color.rgb * 2.0;
        else if (u.sOp == 2)
        {
            float m = u.sMaskFromBase != 0 ? c.a : u.hasSMask != 0 ? smt.sample(bs, i.uvSM).a : 1.0;
            e *= u.sMaskInvert != 0 ? 1.0 - m : m;
        }
        c.rgb = clamp(c.rgb + e, 0.0, 1.0);
    }
    if (u.selfIllum == 2)
        c = float4(mix(under.rgb, c.rgb, c.a), under.a);
    else if (u.selfIllum >= 3)
    {
        // the two passes over the frame as one: blended by the opacity, or added
        float a = c.a * under.a;
        if (u.selfIllum == 4)
            c = float4(mix(under.rgb, c.rgb, a), a);
        else
        {
            float covered = 1.0 - (1.0 - under.a) * (1.0 - a);
            c = float4((under.rgb * under.a * (1.0 - a) + c.rgb * a) / max(covered, 0.0001), covered);
        }
    }
    if (u.modifier == 2)
        c = saturate(c * u.modifierColor);
    if (u.useFog != 0)
        c.rgb = mix(u.fogColor.rgb, c.rgb, clamp((u.fogEnd - i.viewW) / max(u.fogEnd - u.fogStart, 0.001), 0.0, 1.0));
    if (u.alphaRef >= 0.0 && c.a <= u.alphaRef)
        discard_fragment();
    return c;
}
)";

// mirrors the shader's WU
struct WorkUniforms { float L2W[16]; float L2C[16]; float C2W[16]; float Eye[4]; float GlobalColor[4]; float Ambient[4]; int Flags0[4]; int Flags1[4]; int Flags2[4];
    float Terrain[8]; float Proj[24]; float Gen[48]; float Lights[80 * 4]; };
struct AttribDesc { int Type; int Stream; int Offset; int Stride; };
struct VertexUniforms { float Matrix[16]; float Tint[4]; float UVU[4]; float UVV[4]; float BU[4]; float BV[4]; float MU[4]; float MV[4]; float EU[4]; float EV[4]; float EMU[4]; float EMV[4]; float E2U[4]; float E2V[4]; float DU[4]; float DV[4]; float OU[4]; float OV[4]; float BMU[4]; float BMV[4]; float SMU[4]; float SMV[4]; float XU[4]; float XV[4]; };
struct FragmentUniforms { float AlphaRef; int HasTexture; int HasLightmap; int Modulate2X; int CombineOp; int AlphaOp; int InvertMask; int HasMask; float CombineScale;
    float FogStart; float FogEnd; int UseFog; float FogColor[4]; int SelfIllum; int EmissiveOp; int HasEmissive; int HasEmissive2; int ProjFB; int ProjBase; int HasGradient; int HasBase; int CombineLight; int TerrainWeight; int HasDetail; int OpacityMode; int CombineSwap; int MaskSource; float MaskConstant; int ParticleMode;
    int HasDEnv; int DEnvCube; int DEnvOp; int HasBump; float BumpScale; int BumpLuma; float LumaScale; float LumaOffset;
    int HasSEnv; int SEnvCube; int SOp; float SBumpScale; float SLumaScale; float SLumaOffset; int HasSMask; int SMaskFromBase; int SMaskInvert; int HasOuter; int Modifier; int BaseCube; int ProjFades; float OpacityConstant; int Pad[2];
    float Color1[4]; float Color2[4]; float Emissive1[4]; float Emissive2[4]; float ModifierColor[4]; };
static_assert(offsetof(FragmentUniforms, Color1) % 16 == 0, "the shader aligns its float4s to 16 bytes");

// the shader wants a coordinate's u and v rows of the three by two matrix
void SplitUV(const float UV[6], float U[4], float V[4])
{
    U[0] = UV[0]; U[1] = UV[2]; U[2] = UV[4]; U[3] = 0.f;
    V[0] = UV[1]; V[1] = UV[3]; V[2] = UV[5]; V[3] = 0.f;
}

id<MTLDevice> GMetalDevice;
id<MTLCommandQueue> GQueue;
CAMetalLayer* GLayer;
NSWindow* GWindow;
PortWindowDelegate* GDelegate;

id<MTLRenderPipelineState> GPipelines[static_cast<int>(Blend::Count)];
std::map<uint64_t, id<MTLDepthStencilState>> GDepthStates;
id<MTLSamplerState> GSamplers[4];
id<MTLTexture> GDepthTexture;
id<MTLTexture> GOffscreen;

struct FTarget
{
    id<MTLTexture> Color;
    id<MTLTexture> Depth;
    int Width, Height;
};
FTarget* GCurrentTarget;

id<MTLCommandBuffer> GCommands;
id<CAMetalDrawable> GDrawable;
id<MTLTexture> GTarget;
id<MTLTexture> GBackBuffer;
id<MTLTexture> GCurrentDepth;
id<MTLRenderCommandEncoder> GEncoder;

int GTargetWidth, GTargetHeight;
int GViewportX, GViewportY, GViewportW, GViewportH;
bool GClearColor, GClearDepth, GClearStencil;
unsigned GClearStencilValue;
MTLClearColor GClearColorValue;
double GClearDepthValue;

bool NoPresent()
{
    static const bool Value = getenv("AIWHA_NOPRESENT") != nullptr;
    return Value;
}

id<MTLRenderPipelineState> MakePipeline(id<MTLLibrary> Library, Blend Mode)
{
    MTLRenderPipelineDescriptor* Desc = [MTLRenderPipelineDescriptor new];
    Desc.vertexFunction = [Library newFunctionWithName:@"vs"];
    Desc.fragmentFunction = [Library newFunctionWithName:@"fs"];
    Desc.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
    Desc.stencilAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
    MTLRenderPipelineColorAttachmentDescriptor* Color = Desc.colorAttachments[0];
    Color.pixelFormat = MTLPixelFormatBGRA8Unorm;
    Color.blendingEnabled = Mode != Blend::Opaque;
    switch (Mode)
    {
    case Blend::Alpha:
        Color.sourceRGBBlendFactor = Color.sourceAlphaBlendFactor = MTLBlendFactorSourceAlpha;
        Color.destinationRGBBlendFactor = Color.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        break;
    case Blend::Add:
        Color.sourceRGBBlendFactor = Color.sourceAlphaBlendFactor = MTLBlendFactorOne;
        Color.destinationRGBBlendFactor = Color.destinationAlphaBlendFactor = MTLBlendFactorOne;
        break;
    case Blend::Modulate:
        Color.sourceRGBBlendFactor = Color.sourceAlphaBlendFactor = MTLBlendFactorDestinationColor;
        Color.destinationRGBBlendFactor = Color.destinationAlphaBlendFactor = MTLBlendFactorZero;
        break;
    case Blend::Modulate2X:
        Color.sourceRGBBlendFactor = Color.sourceAlphaBlendFactor = MTLBlendFactorDestinationColor;
        Color.destinationRGBBlendFactor = Color.destinationAlphaBlendFactor = MTLBlendFactorSourceColor;
        break;
    case Blend::Premultiplied:
        Color.sourceRGBBlendFactor = Color.sourceAlphaBlendFactor = MTLBlendFactorOne;
        Color.destinationRGBBlendFactor = Color.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        break;
    case Blend::Invisible:
        Color.sourceRGBBlendFactor = Color.sourceAlphaBlendFactor = MTLBlendFactorZero;
        Color.destinationRGBBlendFactor = Color.destinationAlphaBlendFactor = MTLBlendFactorOne;
        break;
    case Blend::Darken:
        Color.sourceRGBBlendFactor = Color.sourceAlphaBlendFactor = MTLBlendFactorZero;
        Color.destinationRGBBlendFactor = Color.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceColor;
        break;
    case Blend::Screen:
        Color.sourceRGBBlendFactor = Color.sourceAlphaBlendFactor = MTLBlendFactorOne;
        Color.destinationRGBBlendFactor = Color.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceColor;
        break;
    case Blend::AlphaAdd:
        Color.sourceRGBBlendFactor = Color.sourceAlphaBlendFactor = MTLBlendFactorSourceAlpha;
        Color.destinationRGBBlendFactor = Color.destinationAlphaBlendFactor = MTLBlendFactorOne;
        break;
    default:
        break;
    }
    NSError* Error = nil;
    id<MTLRenderPipelineState> Result = [GMetalDevice newRenderPipelineStateWithDescriptor:Desc error:&Error];
    if (!Result)
        NSLog(@"pipeline: %@", Error);
    return Result;
}

MTLCompareFunction StencilCompare(int Value)
{
    switch (Value)
    {
    case 1: return MTLCompareFunctionNever;
    case 2: return MTLCompareFunctionLess;
    case 3: return MTLCompareFunctionEqual;
    case 4: return MTLCompareFunctionLessEqual;
    case 5: return MTLCompareFunctionGreater;
    case 6: return MTLCompareFunctionNotEqual;
    case 7: return MTLCompareFunctionGreaterEqual;
    default: return MTLCompareFunctionAlways;
    }
}

MTLStencilOperation StencilOperation(int Value)
{
    switch (Value)
    {
    case 2: return MTLStencilOperationZero;
    case 3: return MTLStencilOperationReplace;
    case 4: return MTLStencilOperationIncrementClamp;
    case 5: return MTLStencilOperationDecrementClamp;
    case 6: return MTLStencilOperationInvert;
    case 7: return MTLStencilOperationIncrementWrap;
    case 8: return MTLStencilOperationDecrementWrap;
    default: return MTLStencilOperationKeep;
    }
}

id<MTLDepthStencilState> DepthState(const port::gfx::DrawState& S)
{
    const uint64_t Key = (S.DepthTest ? 1ull : 0ull) | (S.DepthWrite ? 2ull : 0ull)
        | (static_cast<uint64_t>(S.StencilTest & 15) << 2) | (static_cast<uint64_t>(S.StencilFail & 15) << 6)
        | (static_cast<uint64_t>(S.StencilZFail & 15) << 10) | (static_cast<uint64_t>(S.StencilPass & 15) << 14)
        | (static_cast<uint64_t>(S.StencilMask & 0xff) << 18) | (static_cast<uint64_t>(S.StencilWriteMask & 0xff) << 26);
    auto Found = GDepthStates.find(Key);
    if (Found != GDepthStates.end())
        return Found->second;
    MTLDepthStencilDescriptor* Desc = [MTLDepthStencilDescriptor new];
    Desc.depthCompareFunction = S.DepthTest ? MTLCompareFunctionLessEqual : MTLCompareFunctionAlways;
    Desc.depthWriteEnabled = S.DepthWrite;
    MTLStencilDescriptor* Stencil = [MTLStencilDescriptor new];
    Stencil.stencilCompareFunction = StencilCompare(S.StencilTest);
    Stencil.stencilFailureOperation = StencilOperation(S.StencilFail);
    Stencil.depthFailureOperation = StencilOperation(S.StencilZFail);
    Stencil.depthStencilPassOperation = StencilOperation(S.StencilPass);
    Stencil.readMask = S.StencilMask & 0xff;
    Stencil.writeMask = S.StencilWriteMask & 0xff;
    Desc.frontFaceStencil = Stencil;
    Desc.backFaceStencil = Stencil;
    id<MTLDepthStencilState> State = [GMetalDevice newDepthStencilStateWithDescriptor:Desc];
    GDepthStates[Key] = State;
    return State;
}

id<MTLBuffer> GQueries;
uint64_t GQueryFrame[port::gfx::MaxQueries];
uint64_t GFrameNumber = 1;
std::atomic<uint64_t> GCompletedFrame{0};

void EndEncoder()
{
    if (GEncoder)
    {
        [GEncoder endEncoding];
        GEncoder = nil;
    }
}

void EnsureEncoder()
{
    if (GEncoder || !GTarget)
        return;
    MTLRenderPassDescriptor* Pass = [MTLRenderPassDescriptor renderPassDescriptor];
    Pass.colorAttachments[0].texture = GTarget;
    Pass.colorAttachments[0].loadAction = GClearColor ? MTLLoadActionClear : MTLLoadActionLoad;
    Pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    Pass.colorAttachments[0].clearColor = GClearColorValue;
    Pass.depthAttachment.texture = GCurrentDepth;
    Pass.depthAttachment.loadAction = GClearDepth ? MTLLoadActionClear : MTLLoadActionLoad;
    Pass.depthAttachment.storeAction = MTLStoreActionStore;
    Pass.depthAttachment.clearDepth = GClearDepthValue;
    Pass.stencilAttachment.texture = GCurrentDepth;
    Pass.stencilAttachment.loadAction = GClearStencil ? MTLLoadActionClear : MTLLoadActionLoad;
    Pass.stencilAttachment.storeAction = MTLStoreActionStore;
    Pass.stencilAttachment.clearStencil = GClearStencilValue & 0xff;
    Pass.visibilityResultBuffer = GQueries;
    GClearColor = GClearDepth = GClearStencil = false;
    GEncoder = [GCommands renderCommandEncoderWithDescriptor:Pass];
}

// dev aid: AIWHA_DUMP_DIR writes every 30th frame as a ppm, or every AIWHA_DUMP_EVERY, or on request
void DumpFrame()
{
    static const char* Dir = getenv("AIWHA_DUMP_DIR");
    static int Frame = 0;
    static const int Every = getenv("AIWHA_DUMP_EVERY") ? atoi(getenv("AIWHA_DUMP_EVERY")) : 30;
    int Index = Frame++;
    if (!Dir || !GBackBuffer || (Index % Every && !GMetalDumpRequest))
        return;
    GMetalDumpRequest = false;
    id<MTLTexture> Texture = GBackBuffer;
    NSUInteger Width = Texture.width, Height = Texture.height;
    id<MTLBuffer> Buffer = [GMetalDevice newBufferWithLength:Width * Height * 4 options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> Blit = [GCommands blitCommandEncoder];
    [Blit copyFromTexture:Texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(Width, Height, 1)
                 toBuffer:Buffer destinationOffset:0 destinationBytesPerRow:Width * 4 destinationBytesPerImage:Width * Height * 4];
    [Blit endEncoding];
    [GCommands addCompletedHandler:^(id<MTLCommandBuffer>) {
        char Path[1024];
        snprintf(Path, sizeof(Path), "%s/frame%05d.ppm", Dir, Index);
        FILE* File = fopen(Path, "wb");
        if (!File)
            return;
        fprintf(File, "P6\n%lu %lu\n255\n", (unsigned long)Width, (unsigned long)Height);
        const unsigned char* Pixels = (const unsigned char*)Buffer.contents;
        for (NSUInteger i = 0; i < Width * Height; i++)
        {
            fputc(Pixels[i * 4 + 2], File);
            fputc(Pixels[i * 4 + 1], File);
            fputc(Pixels[i * 4], File);
        }
        fclose(File);
    }];
}

}

namespace {

// the window's content becomes the largest whole multiple of the image in points that fits most of the screen, or
// smaller than one when even that does not fit. main thread only.
void FitWindow(int Width, int Height)
{
    if (!GWindow || (GWindow.styleMask & NSWindowStyleMaskFullScreen))
        return;
    const NSRect Screen = (GWindow.screen ?: NSScreen.mainScreen).visibleFrame;
    const CGFloat Room = fmin(Screen.size.width * 0.8 / Width, Screen.size.height * 0.8 / Height);
    const CGFloat Scale = Room >= 1.0 ? floor(Room) : Room;
    NSRect Frame = [GWindow frameRectForContentRect:NSMakeRect(0, 0, Width * Scale, Height * Scale)];
    const NSRect Old = GWindow.frame;
    // grow or shrink about the old centre, kept on screen
    Frame.origin.x = fmax(Screen.origin.x, NSMidX(Old) - Frame.size.width * 0.5);
    Frame.origin.y = fmax(Screen.origin.y, NSMidY(Old) - Frame.size.height * 0.5);
    [GWindow setFrame:Frame display:YES];
}

id<MTLTexture> MakeDepthTexture(int Width, int Height)
{
    MTLTextureDescriptor* Depth = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float_Stencil8 width:Width height:Height mipmapped:NO];
    Depth.usage = MTLTextureUsageRenderTarget;
    Depth.storageMode = MTLStorageModePrivate;
    return [GMetalDevice newTextureWithDescriptor:Depth];
}

}

void port::gfx::Resize(int width, int height)
{
    if (width == GTargetWidth && height == GTargetHeight)
        return;
    GTargetWidth = width;
    GTargetHeight = height;
    GDepthTexture = MakeDepthTexture(width, height);
    if (NoPresent())
    {
        MTLTextureDescriptor* Color = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:width height:height mipmapped:NO];
        Color.usage = MTLTextureUsageRenderTarget;
        GOffscreen = [GMetalDevice newTextureWithDescriptor:Color];
        return;
    }
    dispatch_sync(dispatch_get_main_queue(), ^{
        GLayer.drawableSize = CGSizeMake(width, height);
        FitWindow(width, height);
    });
}

void port::gfx::SetFullscreen(bool fullscreen)
{
    if (NoPresent())
        return;
    dispatch_async(dispatch_get_main_queue(), ^{
        if (((GWindow.styleMask & NSWindowStyleMaskFullScreen) != 0) != fullscreen)
            [GWindow toggleFullScreen:nil];
    });
}

bool port::gfx::IsFullscreen()
{
    return GWindowFullscreen;
}

bool port::gfx::FramesAheadAvailable() { return false; }
void port::gfx::SetFramesAhead(int frames) {}
void port::gfx::ReleaseFreed() {}
// port: the unsupported mac backend has no multisampling, screenshots or cube render targets (stubs, not built or run
// with them)
bool port::gfx::SupportsSamples(int) { return false; }
// one terrain layer a draw, as before
int port::gfx::MaxTerrainLayers() { return 1; }
void port::gfx::SetSamples(int) {}
void port::gfx::SetAntiAliasing(bool) {}
void port::gfx::CopyBackBuffer(void*) {}
void port::gfx::BackBufferSize(int& width, int& height) { width = height = 0; }
bool port::gfx::ReadBackBuffer(void*, int, int) { return false; }
void* port::gfx::CreateCubeRenderTarget(int) { return nullptr; }
void port::gfx::SetCubeRenderTargetFace(void*, int) {}

// port: the unsupported mac backend shows the frame as drawn
void port::gfx::SetGamma(float) {}
void port::gfx::SetSampling(const Sampling&) {}

void port::gfx::SetVSync(bool vsync)
{
    if (NoPresent())
        return;
    dispatch_async(dispatch_get_main_queue(), ^{
        GLayer.displaySyncEnabled = vsync;
    });
}

void port::gfx::Open(int width, int height)
{
    GTargetWidth = width;
    GTargetHeight = height;
    dispatch_sync(dispatch_get_main_queue(), ^{
        GMetalDevice = MTLCreateSystemDefaultDevice();
        GQueries = [GMetalDevice newBufferWithLength:MaxQueries * sizeof(uint64_t) options:MTLResourceStorageModeShared];
        GQueue = [GMetalDevice newCommandQueue];

        NSError* Error = nil;
        id<MTLLibrary> Library = [GMetalDevice newLibraryWithSource:[NSString stringWithUTF8String:GShaderSource] options:nil error:&Error];
        if (!Library)
            NSLog(@"shaders: %@", Error);
        for (int i = 0; i < static_cast<int>(Blend::Count); i++)
            GPipelines[i] = MakePipeline(Library, static_cast<Blend>(i));

        for (int i = 0; i < 4; i++)
        {
            MTLSamplerDescriptor* Desc = [MTLSamplerDescriptor new];
            Desc.minFilter = Desc.magFilter = MTLSamplerMinMagFilterLinear;
            Desc.mipFilter = MTLSamplerMipFilterLinear;
            Desc.sAddressMode = (i & 1) ? MTLSamplerAddressModeClampToEdge : MTLSamplerAddressModeRepeat;
            Desc.tAddressMode = (i & 2) ? MTLSamplerAddressModeClampToEdge : MTLSamplerAddressModeRepeat;
            GSamplers[i] = [GMetalDevice newSamplerStateWithDescriptor:Desc];
        }

        GDepthTexture = MakeDepthTexture(width, height);

        if (NoPresent())
        {
            MTLTextureDescriptor* Color = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:width height:height mipmapped:NO];
            Color.usage = MTLTextureUsageRenderTarget;
            GOffscreen = [GMetalDevice newTextureWithDescriptor:Color];
            return;
        }

        GWindow = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, width, height)
                                              styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable
                                                        | NSWindowStyleMaskResizable
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
        GDelegate = [PortWindowDelegate new];
        GWindow.delegate = GDelegate;
        GWindow.title = @"Delta Squad";
        GWindow.acceptsMouseMovedEvents = YES;
        GWindow.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
        GWindow.contentMinSize = NSMakeSize(320, 240);
        GWindow.backgroundColor = NSColor.blackColor;

        GLayer = [CAMetalLayer layer];
        GLayer.device = GMetalDevice;
        GLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        GLayer.drawableSize = CGSizeMake(width, height);
        GLayer.framebufferOnly = NO;
        // the image keeps its shape in any window, with black bars around it
        GLayer.contentsGravity = kCAGravityResizeAspect;
        GLayer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);

        NSView* View = GWindow.contentView;
        View.wantsLayer = YES;
        View.layer = GLayer;

        FitWindow(width, height);
        [GWindow center];
        [GWindow makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
    });
    SetViewport(0, 0, width, height);
}

void port::gfx::BeginFrame()
{
    GCommands = [GQueue commandBuffer];
    if (NoPresent())
    {
        GBackBuffer = GOffscreen;
    }
    else
    {
        // the game thread has no autorelease pool, so an autoreleased drawable never went back to the layer
        @autoreleasepool
        {
            GDrawable = [GLayer nextDrawable];
            GBackBuffer = GDrawable.texture;
        }
    }
    GTarget = GBackBuffer;
    GCurrentDepth = GDepthTexture;
    GCurrentTarget = nullptr;
}

namespace {

void MakeTargetTextures(FTarget* Target, int Width, int Height)
{
    Target->Width = Width;
    Target->Height = Height;
    MTLTextureDescriptor* Color = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:Width height:Height mipmapped:NO];
    Color.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    Target->Color = [GMetalDevice newTextureWithDescriptor:Color];
    // d3d keeps one depth stencil surface for every target its size, so the frame start stencil clear covers the FrameFX scene
    Target->Depth = Width == GTargetWidth && Height == GTargetHeight && GDepthTexture ? GDepthTexture : MakeDepthTexture(Width, Height);
}

}

void* port::gfx::CreateRenderTarget(int width, int height)
{
    FTarget* Target = new FTarget;
    MakeTargetTextures(Target, width, height);
    return Target;
}

void port::gfx::ResizeRenderTarget(void* target, int width, int height)
{
    FTarget* Target = static_cast<FTarget*>(target);
    if (Target == GCurrentTarget)
    {
        // finish with the old textures; the next SetRenderTarget binds the new ones
        if (GClearColor || GClearDepth || GClearStencil)
            EnsureEncoder();
        EndEncoder();
        GCurrentTarget = nullptr;
        GTarget = GBackBuffer;
        GCurrentDepth = GDepthTexture;
    }
    MakeTargetTextures(Target, width, height);
}

void port::gfx::DestroyRenderTarget(void* target)
{
    FTarget* Target = static_cast<FTarget*>(target);
    if (Target == GCurrentTarget)
    {
        if (GClearColor || GClearDepth || GClearStencil)
            EnsureEncoder();
        EndEncoder();
        GCurrentTarget = nullptr;
        GTarget = GBackBuffer;
        GCurrentDepth = GDepthTexture;
    }
    // command buffers in flight keep their own references to the textures
    delete Target;
}

void port::gfx::SetRenderTarget(void* target)
{
    FTarget* Target = static_cast<FTarget*>(target);
    if (Target == GCurrentTarget)
        return;
    // a clear still pending belongs to the target being left
    if (GClearColor || GClearDepth || GClearStencil)
        EnsureEncoder();
    EndEncoder();
    GCurrentTarget = Target;
    GTarget = Target ? Target->Color : GBackBuffer;
    GCurrentDepth = Target ? Target->Depth : GDepthTexture;
    SetViewport(0, 0, Target ? Target->Width : GTargetWidth, Target ? Target->Height : GTargetHeight);
}

void* port::gfx::RenderTargetColor(void* target)
{
    return (__bridge void*)static_cast<FTarget*>(target)->Color;
}

void port::gfx::SetViewport(int x, int y, int width, int height)
{
    GViewportX = x;
    GViewportY = y;
    GViewportW = width;
    GViewportH = height;
}

void port::gfx::Clear(bool color, float r, float g, float b, float a, bool depth, float z, bool stencil, unsigned stencilValue)
{
    // a d3d clear stays inside the viewport. a split screen view covers part of the target, so it clears with a quad.
    const int TargetW = GCurrentTarget ? GCurrentTarget->Width : GTargetWidth;
    const int TargetH = GCurrentTarget ? GCurrentTarget->Height : GTargetHeight;
    if (GViewportX != 0 || GViewportY != 0 || GViewportW != TargetW || GViewportH != TargetH)
    {
        if (!color && !depth && !stencil)
            return;
        DrawState State = {};
        // an oversized quad in clip space, so the half pixel shift still leaves the whole viewport covered
        State.Matrix[0] = State.Matrix[5] = State.Matrix[10] = State.Matrix[15] = 1.f;
        State.Tint[0] = r;
        State.Tint[1] = g;
        State.Tint[2] = b;
        State.Tint[3] = a;
        const float Identity[6] = { 1.f, 0.f, 0.f, 1.f, 0.f, 0.f };
        memcpy(State.UV, Identity, sizeof(Identity));
        memcpy(State.UV2, Identity, sizeof(Identity));
        memcpy(State.MaskUV, Identity, sizeof(Identity));
        State.CombineOp = -1;
        State.CombineScale = 1.f;
        State.BlendMode = color ? Blend::Opaque : Blend::Invisible;
        State.DepthTest = false;
        State.DepthWrite = depth;
        State.AlphaRef = -1.f;
        State.ProjectorFB = -1;
        State.StencilTest = 8;
        State.StencilFail = State.StencilZFail = 1;
        State.StencilPass = stencil ? 3 : 1;
        State.StencilRef = stencilValue & 0xff;
        State.StencilMask = 0xff;
        State.StencilWriteMask = stencil ? 0xff : 0;
        const float Z = depth ? z : 0.f;
        const float Quad[4][3] = { { -2.f, 2.f, Z }, { 2.f, 2.f, Z }, { -2.f, -2.f, Z }, { 2.f, -2.f, Z } };
        Geometry G;
        G.Primitive = Prim::TriangleStrip;
        G.NumStreams = 1;
        G.Streams[0].Data = Quad;
        G.Streams[0].Bytes = sizeof(Quad);
        G.Streams[0].Stride = sizeof(Quad[0]);
        G.Attribs[AttribPosition] = { AttribType::Float3, 0, 0 };
        G.VertexCount = 4;
        Draw(State, G);
        return;
    }
    if (stencil)
    {
        GClearStencil = true;
        GClearStencilValue = stencilValue;
    }
    EndEncoder();
    if (color)
    {
        GClearColor = true;
        GClearColorValue = MTLClearColorMake(r, g, b, a);
    }
    if (depth)
    {
        GClearDepth = true;
        GClearDepthValue = z;
    }
}

void* port::gfx::CreateTexture(Format format, int width, int height, int mips)
{
    MTLPixelFormat Pixel = MTLPixelFormatBGRA8Unorm;
    if (format == Format::DXT1)
        Pixel = MTLPixelFormatBC1_RGBA;
    else if (format == Format::DXT3)
        Pixel = MTLPixelFormatBC2_RGBA;
    else if (format == Format::DXT5)
        Pixel = MTLPixelFormatBC3_RGBA;
    else if (format == Format::V8U8)
        Pixel = MTLPixelFormatRG8Snorm;
    else if (format == Format::RGBA8Snorm)
        Pixel = MTLPixelFormatRGBA8Snorm;
    MTLTextureDescriptor* Desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:Pixel width:width height:height mipmapped:mips > 1];
    Desc.mipmapLevelCount = mips;
    Desc.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> Texture = [GMetalDevice newTextureWithDescriptor:Desc];
    return (__bridge_retained void*)Texture;
}

void port::gfx::UploadTexture(void* texture, int mip, int width, int height, const void* data, int bytesPerRow)
{
    id<MTLTexture> Texture = (__bridge id<MTLTexture>)texture;
    [Texture replaceRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:mip withBytes:data bytesPerRow:bytesPerRow];
}

namespace {

struct FHwProgram
{
    id<MTLFunction> Vertex;
    id<MTLFunction> Fragment;
    std::map<int, id<MTLRenderPipelineState>> Pipelines;
};

MTLBlendFactor HwBlendFactor(int Value)
{
    switch (Value)
    {
    case 1: return MTLBlendFactorZero;
    case 3: return MTLBlendFactorSourceColor;
    case 4: return MTLBlendFactorOneMinusSourceColor;
    case 5: return MTLBlendFactorSourceAlpha;
    case 6: return MTLBlendFactorOneMinusSourceAlpha;
    case 7: return MTLBlendFactorDestinationAlpha;
    case 8: return MTLBlendFactorOneMinusDestinationAlpha;
    case 9: return MTLBlendFactorDestinationColor;
    case 10: return MTLBlendFactorOneMinusDestinationColor;
    case 11: return MTLBlendFactorSourceAlphaSaturated;
    default: return MTLBlendFactorOne;
    }
}

id<MTLRenderPipelineState> HwPipeline(FHwProgram* Program, const port::gfx::HwDrawState& S)
{
    const int Key = (S.BlendEnable ? 1 : 0) | (S.SrcBlend << 1) | (S.DestBlend << 9);
    auto Found = Program->Pipelines.find(Key);
    if (Found != Program->Pipelines.end())
        return Found->second;
    MTLRenderPipelineDescriptor* Desc = [MTLRenderPipelineDescriptor new];
    Desc.vertexFunction = Program->Vertex;
    Desc.fragmentFunction = Program->Fragment;
    Desc.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
    Desc.stencilAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
    MTLRenderPipelineColorAttachmentDescriptor* Color = Desc.colorAttachments[0];
    Color.pixelFormat = MTLPixelFormatBGRA8Unorm;
    Color.blendingEnabled = S.BlendEnable;
    Color.sourceRGBBlendFactor = Color.sourceAlphaBlendFactor = HwBlendFactor(S.SrcBlend);
    Color.destinationRGBBlendFactor = Color.destinationAlphaBlendFactor = HwBlendFactor(S.DestBlend);
    NSError* Error = nil;
    id<MTLRenderPipelineState> State = [GMetalDevice newRenderPipelineStateWithDescriptor:Desc error:&Error];
    if (!State)
        fprintf(stderr, "hardware shader pipeline failed: %s\n", Error.localizedDescription.UTF8String);
    Program->Pipelines[Key] = State;
    return State;
}

}

void* port::gfx::CreateHwProgram(const char* vertexText, const char* pixelText, const char* macros, unsigned cubeStages, unsigned colorInputs)
{
    std::string Source;
    if (!TranslateHardwareShader(vertexText, pixelText, macros, cubeStages, Source))
        return nullptr;
    NSError* Error = nil;
    id<MTLLibrary> Library = [GMetalDevice newLibraryWithSource:[NSString stringWithUTF8String:Source.c_str()] options:nil error:&Error];
    if (!Library)
    {
        fprintf(stderr, "hardware shader compile failed: %s\n", Error.localizedDescription.UTF8String);
        return nullptr;
    }
    FHwProgram* Program = new FHwProgram;
    Program->Vertex = [Library newFunctionWithName:@"vsmain"];
    Program->Fragment = [Library newFunctionWithName:@"fsmain"];
    return Program;
}

int port::gfx::HwProgramInputCount(void* program)
{
    return 0;
}

// metal draws hardware shaders from built input rows
bool port::gfx::SupportsHwStreams()
{
    return false;
}

void port::gfx::DrawHwStreams(const HwDrawState& state, Prim prim, const Stream* streams, int numStreams, const HwInput* inputs, int numInputs,
    int firstVertex, int vertexCount, const uint32_t* indices, int indexCount, void* keptIndices16)
{
}

void port::gfx::DrawHw(const HwDrawState& state, Prim prim, const float* inputs, int vertexCount, int inputsPerVertex, const uint32_t* indices, int indexCount,
    void* keptInputs, void* keptIndices16)
{
    if (!GCommands || !GTarget || vertexCount <= 0 || !state.Program)
        return;
    id<MTLRenderPipelineState> Pipeline = HwPipeline(static_cast<FHwProgram*>(state.Program), state);
    if (!Pipeline)
        return;
    EnsureEncoder();

    MTLPrimitiveType Type = MTLPrimitiveTypeTriangle;
    switch (prim)
    {
    case Prim::Points: Type = MTLPrimitiveTypePoint; break;
    case Prim::Lines: Type = MTLPrimitiveTypeLine; break;
    case Prim::LineStrip: Type = MTLPrimitiveTypeLineStrip; break;
    case Prim::TriangleStrip: Type = MTLPrimitiveTypeTriangleStrip; break;
    default: break;
    }

    MTLViewport Viewport = {(double)GViewportX, (double)GViewportY, (double)GViewportW, (double)GViewportH, 0.0, 1.0};
    [GEncoder setViewport:Viewport];
    [GEncoder setRenderPipelineState:Pipeline];
    [GEncoder setDepthStencilState:DepthState(state.Base)];
    [GEncoder setStencilReferenceValue:state.Base.StencilRef & 0xff];
    [GEncoder setCullMode:state.Base.Cull == 0 ? MTLCullModeNone : MTLCullModeBack];
    [GEncoder setFrontFacingWinding:state.Base.Cull == 2 ? MTLWindingClockwise : MTLWindingCounterClockwise];
    // the encoder keeps the last draw's bias, so a hardware shader sets its own
    [GEncoder setDepthBias:state.Base.ZBias ? -2.f * state.Base.ZBias : 0.f slopeScale:state.Base.ZBias ? -1.f : 0.f clamp:0.f];

    id<MTLBuffer> Inputs = [GMetalDevice newBufferWithBytes:inputs length:vertexCount * inputsPerVertex * 16 options:MTLResourceStorageModeShared];
    [GEncoder setVertexBuffer:Inputs offset:0 atIndex:0];
    [GEncoder setVertexBytes:state.VertexConstants length:sizeof(state.VertexConstants) atIndex:1];
    [GEncoder setVertexBytes:&inputsPerVertex length:sizeof(int) atIndex:2];
    const float HalfPixel[2] = {1.f / static_cast<float>(GViewportW), 1.f / static_cast<float>(GViewportH)};
    [GEncoder setVertexBytes:HalfPixel length:sizeof(HalfPixel) atIndex:3];
    [GEncoder setFragmentBytes:state.PixelConstants length:sizeof(state.PixelConstants) atIndex:0];
    const float AlphaRef = state.Base.AlphaRef;
    [GEncoder setFragmentBytes:&AlphaRef length:sizeof(float) atIndex:1];
    [GEncoder setFragmentBytes:state.Linear length:sizeof(state.Linear) atIndex:2];
    [GEncoder setFragmentBytes:state.BumpScale length:sizeof(state.BumpScale) atIndex:3];
    // an empty stage reads (0, 0, 0, 1) as on d3d, not the texture the last draw left bound
    static id<MTLTexture> Empty = nil, EmptyCube = nil;
    if (!Empty)
    {
        const uint32_t Black = 0xff000000;
        MTLTextureDescriptor* Desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:1 height:1 mipmapped:NO];
        Desc.usage = MTLTextureUsageShaderRead;
        Empty = [GMetalDevice newTextureWithDescriptor:Desc];
        [Empty replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&Black bytesPerRow:4];
        MTLTextureDescriptor* CubeDesc = [MTLTextureDescriptor textureCubeDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm size:1 mipmapped:NO];
        CubeDesc.usage = MTLTextureUsageShaderRead;
        EmptyCube = [GMetalDevice newTextureWithDescriptor:CubeDesc];
        for (int Face = 0; Face < 6; Face++)
            [EmptyCube replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 slice:Face withBytes:&Black bytesPerRow:4 bytesPerImage:4];
    }
    for (int i = 0; i < 4; i++)
    {
        id<MTLTexture> Texture = state.Textures[i] ? (__bridge id<MTLTexture>)state.Textures[i] : (state.CubeStages & (1u << i)) ? EmptyCube : Empty;
        [GEncoder setFragmentTexture:Texture atIndex:i];
        [GEncoder setFragmentSamplerState:GSamplers[(state.ClampU[i] ? 1 : 0) | (state.ClampV[i] ? 2 : 0)] atIndex:i];
    }

    if (indices)
    {
        id<MTLBuffer> IndexBuffer = [GMetalDevice newBufferWithBytes:indices length:indexCount * sizeof(uint32_t) options:MTLResourceStorageModeShared];
        [GEncoder drawIndexedPrimitives:Type indexCount:indexCount indexType:MTLIndexTypeUInt32 indexBuffer:IndexBuffer indexBufferOffset:0];
    }
    else
    {
        [GEncoder drawPrimitives:Type vertexStart:0 vertexCount:vertexCount];
    }
}

void* port::gfx::CreateCubeTexture(Format format, int size, int mips)
{
    MTLPixelFormat Pixel = MTLPixelFormatBGRA8Unorm;
    if (format == Format::DXT1)
        Pixel = MTLPixelFormatBC1_RGBA;
    else if (format == Format::DXT3)
        Pixel = MTLPixelFormatBC2_RGBA;
    else if (format == Format::DXT5)
        Pixel = MTLPixelFormatBC3_RGBA;
    MTLTextureDescriptor* Desc = [MTLTextureDescriptor textureCubeDescriptorWithPixelFormat:Pixel size:size mipmapped:mips > 1];
    Desc.mipmapLevelCount = mips;
    Desc.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> Texture = [GMetalDevice newTextureWithDescriptor:Desc];
    return (__bridge_retained void*)Texture;
}

void port::gfx::UploadCubeFace(void* texture, int face, int mip, int size, const void* data, int bytesPerRow)
{
    id<MTLTexture> Texture = (__bridge id<MTLTexture>)texture;
    [Texture replaceRegion:MTLRegionMake2D(0, 0, size, size) mipmapLevel:mip slice:face withBytes:data bytesPerRow:bytesPerRow bytesPerImage:0];
}

void port::gfx::DestroyTexture(void* texture)
{
    id<MTLTexture> Texture = (__bridge_transfer id<MTLTexture>)texture;
    Texture = nil;
}

void* port::gfx::CreateBuffer(const void* data, int bytes)
{
    id<MTLBuffer> Buffer = [GMetalDevice newBufferWithBytes:data length:bytes options:MTLResourceStorageModeShared];
    return (__bridge_retained void*)Buffer;
}

void port::gfx::DestroyBuffer(void* buffer)
{
    id<MTLBuffer> Buffer = (__bridge_transfer id<MTLBuffer>)buffer;
    Buffer = nil;
}

void port::gfx::Draw(const DrawState& state, const Geometry& geometry)
{
    const int Count = geometry.IndexData ? geometry.IndexCount : geometry.VertexCount;
    if (!GCommands || !GTarget || Count <= 0)
        return;
    EnsureEncoder();

    MTLPrimitiveType Type = MTLPrimitiveTypeTriangle;
    switch (geometry.Primitive)
    {
    case Prim::Points: Type = MTLPrimitiveTypePoint; break;
    case Prim::Lines: Type = MTLPrimitiveTypeLine; break;
    case Prim::LineStrip: Type = MTLPrimitiveTypeLineStrip; break;
    case Prim::Triangles: Type = MTLPrimitiveTypeTriangle; break;
    case Prim::TriangleStrip: Type = MTLPrimitiveTypeTriangleStrip; break;
    }

    MTLViewport Viewport = {(double)GViewportX, (double)GViewportY, (double)GViewportW, (double)GViewportH, 0.0, 1.0};
    [GEncoder setViewport:Viewport];
    [GEncoder setRenderPipelineState:GPipelines[static_cast<int>(state.BlendMode)]];
    [GEncoder setDepthStencilState:DepthState(state)];
    [GEncoder setStencilReferenceValue:state.StencilRef & 0xff];
    [GEncoder setCullMode:state.Cull == 0 ? MTLCullModeNone : MTLCullModeBack];
    [GEncoder setFrontFacingWinding:state.Cull == 2 ? MTLWindingClockwise : MTLWindingCounterClockwise];
    // pulls decals and projectors toward the camera, as the xbox z bias does
    [GEncoder setDepthBias:state.ZBias ? -2.f * state.ZBias : 0.f slopeScale:state.ZBias ? -1.f : 0.f clamp:0.f];

    VertexUniforms VU;
    memcpy(VU.Matrix, state.Matrix, sizeof(VU.Matrix));
    // xbox pixel centres sit on whole coordinates and metal's on halves: move everything half a pixel right and down
    for (int Col = 0; Col < 4; Col++)
    {
        VU.Matrix[Col * 4 + 0] += VU.Matrix[Col * 4 + 3] / static_cast<float>(GViewportW);
        VU.Matrix[Col * 4 + 1] -= VU.Matrix[Col * 4 + 3] / static_cast<float>(GViewportH);
    }
    memcpy(VU.Tint, state.Tint, sizeof(VU.Tint));
    SplitUV(state.UV, VU.UVU, VU.UVV);
    SplitUV(state.UV2, VU.BU, VU.BV);
    SplitUV(state.MaskUV, VU.MU, VU.MV);
    SplitUV(state.EmissiveUV, VU.EU, VU.EV);
    SplitUV(state.EmissiveMaskUV, VU.EMU, VU.EMV);
    SplitUV(state.EmissiveUV2, VU.E2U, VU.E2V);
    SplitUV(state.DetailUV, VU.DU, VU.DV);
    SplitUV(state.OpacityUV, VU.OU, VU.OV);
    SplitUV(state.BumpUV, VU.BMU, VU.BMV);
    SplitUV(state.SpecMaskUV, VU.SMU, VU.SMV);
    SplitUV(state.OuterUV, VU.XU, VU.XV);
    [GEncoder setVertexBytes:&VU length:sizeof(VU) atIndex:1];
    FragmentUniforms FU = {state.AlphaRef, state.Texture || state.BaseCube, state.Lightmap != nullptr, state.Modulate2X,
        state.CombineOp, state.AlphaOp, state.InvertMask, state.MaskTexture != nullptr, state.CombineScale,
        state.FogStart, state.FogEnd, state.Fog, {state.FogColor[0], state.FogColor[1], state.FogColor[2], 1.f},
        state.SelfIllumination, state.EmissiveOp, state.Emissive != nullptr, state.Emissive2 != nullptr,
        state.ProjectorFB, state.ProjectorBase, state.Gradient != nullptr, state.Texture2 != nullptr, state.CombineLight, state.TerrainWeight, state.Detail != nullptr, state.OpacityMode, state.CombineSwap, state.MaskSource, state.MaskConstant, state.ParticleMode,
        state.DiffuseEnv != nullptr, state.DiffuseEnvCube, state.DiffuseEnvOp, state.Bump != nullptr, state.BumpScale, state.BumpLuma, state.LumaScale, state.LumaOffset,
        state.SpecEnv != nullptr, state.SpecEnvCube, state.SpecOp, state.SpecBumpScale, state.SpecLumaScale, state.SpecLumaOffset, state.SpecMask != nullptr, state.SpecMaskFromBase,
        state.SpecMaskInvert, state.Outer != nullptr, state.Modifier, state.BaseCube != nullptr, state.ProjectorFades, state.OpacityConstant};
    memcpy(FU.Color1, state.Color1, sizeof(FU.Color1));
    memcpy(FU.Color2, state.Color2, sizeof(FU.Color2));
    memcpy(FU.Emissive1, state.EmissiveColor, sizeof(FU.Emissive1));
    memcpy(FU.Emissive2, state.EmissiveColor2, sizeof(FU.Emissive2));
    memcpy(FU.ModifierColor, state.ModifierColor, sizeof(FU.ModifierColor));
    [GEncoder setFragmentBytes:&FU length:sizeof(FU) atIndex:0];
    if (state.Texture)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.Texture atIndex:0];
        [GEncoder setFragmentSamplerState:GSamplers[(state.ClampU ? 1 : 0) | (state.ClampV ? 2 : 0)] atIndex:0];
    }
    if (state.Detail)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.Detail atIndex:10];
        [GEncoder setFragmentSamplerState:GSamplers[0] atIndex:10];
    }
    if (state.Opacity)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.Opacity atIndex:11];
        [GEncoder setFragmentSamplerState:GSamplers[0] atIndex:11];
    }
    if (state.BaseCube)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.BaseCube atIndex:13];
        [GEncoder setFragmentSamplerState:GSamplers[3] atIndex:13];
    }
    if (state.DiffuseEnv)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.DiffuseEnv atIndex:state.DiffuseEnvCube ? 13 : 12];
        [GEncoder setFragmentSamplerState:GSamplers[3] atIndex:state.DiffuseEnvCube ? 13 : 12];
    }
    if (state.Bump)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.Bump atIndex:14];
        [GEncoder setFragmentSamplerState:GSamplers[0] atIndex:14];
    }
    if (state.SpecEnv)
    {
        // the specular stage shares the env samplers (clamped) and the bump one (wrapped) for its mask
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.SpecEnv atIndex:state.SpecEnvCube ? 16 : 15];
        [GEncoder setFragmentSamplerState:GSamplers[3] atIndex:12];
        [GEncoder setFragmentSamplerState:GSamplers[3] atIndex:13];
        [GEncoder setFragmentSamplerState:GSamplers[0] atIndex:14];
    }
    if (state.SpecMask)
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.SpecMask atIndex:17];
    if (state.Lightmap)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.Lightmap atIndex:1];
        [GEncoder setFragmentSamplerState:GSamplers[3] atIndex:1];
    }
    if (state.Texture2)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.Texture2 atIndex:2];
        [GEncoder setFragmentSamplerState:GSamplers[0] atIndex:2];
    }
    if (state.MaskTexture)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.MaskTexture atIndex:3];
        [GEncoder setFragmentSamplerState:GSamplers[state.TerrainWeight ? 3 : 0] atIndex:3];
    }
    if (state.Emissive)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.Emissive atIndex:4];
        [GEncoder setFragmentSamplerState:GSamplers[0] atIndex:4];
    }
    if (state.EmissiveMask)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.EmissiveMask atIndex:5];
        [GEncoder setFragmentSamplerState:GSamplers[0] atIndex:5];
    }
    if (state.Emissive2)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.Emissive2 atIndex:6];
        [GEncoder setFragmentSamplerState:GSamplers[0] atIndex:4];
    }
    if (state.Outer)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.Outer atIndex:7];
        [GEncoder setFragmentSamplerState:GSamplers[0] atIndex:2];
    }
    if (state.Gradient)
    {
        [GEncoder setFragmentTexture:(__bridge id<MTLTexture>)state.Gradient atIndex:8];
        [GEncoder setFragmentSamplerState:GSamplers[3] atIndex:8];
    }

    // the fixed function vertex work
    const VertexWork& W = state.Work;
    static WorkUniforms WU;
    WU = WorkUniforms();
    memcpy(WU.L2W, W.LocalToWorld, sizeof(WU.L2W));
    memcpy(WU.L2C, W.LocalToCamera, sizeof(WU.L2C));
    memcpy(WU.C2W, W.CameraToWorld, sizeof(WU.C2W));
    memcpy(WU.Eye, W.Eye, 12);
    memcpy(WU.GlobalColor, W.GlobalColor, 16);
    memcpy(WU.Ambient, W.Ambient, 12);
    WU.Flags0[0] = W.ColorSource;
    WU.Flags0[1] = W.Lit;
    WU.Flags0[2] = W.Lit && W.StaticAdd;
    WU.Flags0[3] = W.Lit ? W.NumLights : 0;
    WU.Flags1[0] = W.Terrain;
    WU.Flags1[1] = state.ProjectorFB >= 0 ? W.Projector : 0;
    WU.Flags1[2] = W.Projector == 2 && W.ProjectorAtten;
    WU.Flags2[0] = W.DiffuseGen.On;
    WU.Flags2[1] = W.SpecGen.On;
    WU.Flags2[2] = W.CoordsGen.On;
    WU.Flags2[3] = W.UVSplit;
    memcpy(WU.Terrain, W.TerrainU, 16);
    memcpy(WU.Terrain + 4, W.TerrainV, 16);
    memcpy(WU.Proj + 0, W.ProjS, 16);
    memcpy(WU.Proj + 4, W.ProjT, 16);
    memcpy(WU.Proj + 8, W.ProjQ, 16);
    memcpy(WU.Proj + 12, W.GradS, 16);
    memcpy(WU.Proj + 16, W.GradT, 16);
    memcpy(WU.Proj + 20, W.ProjectorAxis, 12);
    // per generator: its flags, then its matrix's columns (identity without one)
    const EnvGen* Gens[3] = {&W.DiffuseGen, &W.SpecGen, &W.CoordsGen};
    for (int g = 0; g < 3; g++)
    {
        float* Out = WU.Gen + g * 16;
        Out[0] = Gens[g]->Normal ? 1.f : 0.f;
        Out[1] = Gens[g]->World ? 1.f : 0.f;
        Out[2] = Gens[g]->Sphere ? 1.f : 0.f;
        for (int Col = 0; Col < 3; Col++)
            for (int Row = 0; Row < 3; Row++)
                Out[4 + Col * 4 + Row] = Gens[g]->HasMatrix ? Gens[g]->Matrix[Row * 3 + Col] : (Row == Col ? 1.f : 0.f);
    }
    // per light: position and type, direction and range, spot direction and cos theta, colour and cos phi, falloff
    for (int i = 0; i < WU.Flags0[3]; i++)
    {
        const Light& L = W.Lights[i];
        const float Rows[20] = {L.Position[0], L.Position[1], L.Position[2], static_cast<float>(L.Type),
            L.Direction[0], L.Direction[1], L.Direction[2], L.Range,
            L.SpotDirection[0], L.SpotDirection[1], L.SpotDirection[2], L.CosTheta,
            L.Color[0], L.Color[1], L.Color[2], L.CosPhi,
            L.A0, L.A1, L.A2, 0.f};
        memcpy(WU.Lights + i * 20, Rows, sizeof(Rows));
    }
    [GEncoder setVertexBytes:&WU length:sizeof(WU) atIndex:2];

    // the shader fetches each input from its stream by the vertex number
    AttribDesc Attribs[AttribCount] = {};
    for (int a = 0; a < AttribCount; a++)
    {
        const AttribSource& From = geometry.Attribs[a];
        if (From.Type == AttribType::None || From.Stream >= geometry.NumStreams)
            continue;
        Attribs[a].Type = From.Type == AttribType::Float2 ? 1 : From.Type == AttribType::Float3 ? 2 : 3;
        Attribs[a].Stream = From.Stream;
        Attribs[a].Offset = From.Offset;
        Attribs[a].Stride = geometry.Streams[From.Stream].Stride;
    }
    [GEncoder setVertexBytes:Attribs length:sizeof(Attribs) atIndex:3];
    static id<MTLBuffer> Empty = [GMetalDevice newBufferWithLength:64 options:MTLResourceStorageModeShared];
    for (int i = 0; i < MaxStreams; i++)
    {
        id<MTLBuffer> Buffer = Empty;
        if (i < geometry.NumStreams)
        {
            const Stream& From = geometry.Streams[i];
            if (From.Buffer)
                Buffer = (__bridge id<MTLBuffer>)From.Buffer;
            else if (From.Data && From.Bytes > 0)
                Buffer = [GMetalDevice newBufferWithBytes:From.Data length:From.Bytes options:MTLResourceStorageModeShared];
        }
        [GEncoder setVertexBuffer:Buffer offset:0 atIndex:4 + i];
    }

    if (!geometry.IndexData)
    {
        [GEncoder drawPrimitives:Type vertexStart:geometry.FirstVertex vertexCount:Count];
        return;
    }
    const MTLIndexType IndexType = geometry.IndexSize == 4 ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16;
    id<MTLBuffer> IndexBuffer = nil;
    NSUInteger IndexOffset = 0;
    // a kept buffer is used in place when its offset is aligned as metal wants
    if (geometry.IndexBuffer && (geometry.FirstIndex * geometry.IndexSize) % 4 == 0)
    {
        IndexBuffer = (__bridge id<MTLBuffer>)geometry.IndexBuffer;
        IndexOffset = geometry.FirstIndex * geometry.IndexSize;
    }
    else
        IndexBuffer = [GMetalDevice newBufferWithBytes:geometry.IndexData length:Count * geometry.IndexSize options:MTLResourceStorageModeShared];
    [GEncoder drawIndexedPrimitives:Type indexCount:Count indexType:IndexType indexBuffer:IndexBuffer indexBufferOffset:IndexOffset
        instanceCount:1 baseVertex:geometry.BaseVertex baseInstance:0];
}

void port::gfx::BeginQuery(int slot)
{
    EnsureEncoder();
    if (!GEncoder)
        return;
    static_cast<uint64_t*>(GQueries.contents)[slot] = 0;
    GQueryFrame[slot] = GFrameNumber;
    [GEncoder setVisibilityResultMode:MTLVisibilityResultModeCounting offset:slot * sizeof(uint64_t)];
}

void port::gfx::EndQuery()
{
    if (GEncoder)
        [GEncoder setVisibilityResultMode:MTLVisibilityResultModeDisabled offset:0];
}

bool port::gfx::QueryResult(int slot, unsigned& samples)
{
    if (!GQueries || !GQueryFrame[slot] || GQueryFrame[slot] > GCompletedFrame.load())
        return false;
    samples = static_cast<unsigned>(static_cast<uint64_t*>(GQueries.contents)[slot]);
    return true;
}

void port::gfx::EndFrame(bool show)
{
    if (!GCommands)
        return;
    // a clear with nothing drawn after it still has to happen
    if (GClearColor || GClearDepth || GClearStencil)
        EnsureEncoder();
    EndEncoder();
    if (show)
        DumpFrame();
    if (GDrawable && show)
        [GCommands presentDrawable:GDrawable];
    const uint64_t Finished = GFrameNumber++;
    [GCommands addCompletedHandler:^(id<MTLCommandBuffer>) { GCompletedFrame.store(Finished); }];
    [GCommands commit];
    if (NoPresent())
        [GCommands waitUntilCompleted];
    GCommands = nil;
    GDrawable = nil;
    GTarget = nil;
    GBackBuffer = nil;
    GCurrentTarget = nullptr;
}

// the mac draws on the game thread: no frame memory, and jobs run at once
void* port::gfx::FrameAlloc(int bytes)
{
    return nullptr;
}

void port::gfx::RunJob(void (*fn)(void*), void* arg)
{
    fn(arg);
}

void port::gfx::WaitJobs() {}
