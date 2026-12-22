// the opengl 4.5 graphics backend, in an sdl window. it follows the mac's MetalGfx.mm: the same fixed function shader
// and the same hardware shader translation, in glsl. it draws on the game thread, which holds the context.
//
// glClipControl puts the window origin at the top left and depth at 0 to 1, as in d3d: row 0 of every framebuffer and
// texture is the image's top, so render targets are sampled as the engine expects and viewports keep d3d's numbers.
// only the window's own framebuffer is the other way up, and showing the frame flips it.
#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
// on windows SDL_opengl.h brings in windows.h, whose DrawState macro would rename the port's DrawState here only
#ifdef DrawState
#undef DrawState
#endif

#include "HardwareShaderGlsl.h"
#include "PortGfx.h"
#include "SdlHost.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

// set by the auto test to dump the next frame
extern bool GMetalDumpRequest;

namespace port::gfx {

namespace {

// every gl function the backend calls, loaded from the context. inside this namespace the names below hide the
// prototypes, so the code reads as plain gl.
#define AIWHA_GL_FUNCTIONS(X) \
    X(glGetString) X(glGetStringi) X(glGetIntegerv) X(glGetFloatv) X(glGetError) X(glEnable) X(glDisable) X(glViewport) X(glScissor) \
    X(glClear) X(glClearColor) X(glClearDepthf) X(glClearStencil) X(glColorMask) X(glDepthMask) X(glDepthFunc) \
    X(glStencilFunc) X(glStencilOp) X(glStencilMask) X(glCullFace) X(glFrontFace) X(glPolygonOffset) X(glBlendFunc) \
    X(glPixelStorei) X(glFlush) X(glFinish) X(glDrawArrays) X(glDrawElements) X(glDrawElementsBaseVertex) X(glClipControl) \
    X(glCreateTextures) X(glDeleteTextures) X(glTextureStorage2D) X(glTextureSubImage2D) X(glTextureSubImage3D) \
    X(glCompressedTextureSubImage2D) X(glCompressedTextureSubImage3D) X(glGetTextureImage) X(glBindTextures) X(glBindTextureUnit) \
    X(glTextureParameteri) X(glCreateSamplers) X(glSamplerParameteri) X(glSamplerParameterf) X(glBindSamplers) X(glBindSampler) \
    X(glCreateBuffers) X(glDeleteBuffers) X(glNamedBufferStorage) X(glMapNamedBufferRange) X(glBindBufferRange) \
    X(glCreateVertexArrays) X(glBindVertexArray) X(glEnableVertexArrayAttrib) X(glDisableVertexArrayAttrib) \
    X(glVertexArrayAttribFormat) X(glVertexArrayAttribBinding) X(glVertexArrayVertexBuffer) X(glVertexArrayElementBuffer) \
    X(glCreateFramebuffers) X(glDeleteFramebuffers) X(glNamedFramebufferTexture) X(glNamedFramebufferRenderbuffer) \
    X(glCheckNamedFramebufferStatus) X(glBindFramebuffer) X(glBlitNamedFramebuffer) X(glCreateRenderbuffers) \
    X(glDeleteRenderbuffers) X(glNamedRenderbufferStorage) X(glCreateShader) X(glShaderSource) X(glCompileShader) \
    X(glGetShaderiv) X(glGetShaderInfoLog) X(glDeleteShader) X(glCreateProgram) X(glAttachShader) X(glBindAttribLocation) \
    X(glLinkProgram) X(glDetachShader) X(glDeleteProgram) X(glGetProgramiv) X(glGetProgramInfoLog) X(glUseProgram) X(glGetUniformLocation) \
    X(glProgramUniform1i) X(glProgramUniform1f) X(glProgramUniform4fv) X(glCreateQueries) X(glBeginQuery) X(glEndQuery) \
    X(glGetQueryObjectuiv) X(glFenceSync) X(glClientWaitSync) X(glDeleteSync) X(glDebugMessageCallback) X(glDebugMessageControl) X(glDebugMessageInsert) \
    X(glNamedRenderbufferStorageMultisample) X(glNamedFramebufferTextureLayer) X(glGetInternalformativ) X(glPolygonMode)
#define AIWHA_GL_DECLARE(Name) decltype(&::Name) Name = nullptr;
AIWHA_GL_FUNCTIONS(AIWHA_GL_DECLARE)
#undef AIWHA_GL_DECLARE

bool LoadFunctions()
{
    bool bAll = true;
#define AIWHA_GL_LOAD(Name) \
    Name = reinterpret_cast<decltype(Name)>(SDL_GL_GetProcAddress(#Name)); \
    if (!Name) \
    { \
        SDL_Log("opengl: no %s", #Name); \
        bAll = false; \
    }
    AIWHA_GL_FUNCTIONS(AIWHA_GL_LOAD)
#undef AIWHA_GL_LOAD
    return bAll;
}

const char* const GFixedVertex = R"(#version 450 core
// the fixed function vertex work. flags0: colour source, lit, static add, lights. flags1: terrain, projector mode,
// projector fade. flags2: diffuse, specular and coordinate generators, coordinate split.
layout(std140, binding = 0) uniform VU { mat4 m; vec4 tint; vec4 uvs[22]; ivec4 vflags; };
layout(std140, binding = 1) uniform WU { mat4 l2w; mat4 l2c; mat4 c2w; vec4 eye; vec4 gcolor; vec4 amb; ivec4 flags0; ivec4 flags1;
    ivec4 flags2; vec4 terrain[6]; vec4 proj[6]; vec4 gen[12]; vec4 lights[80]; };
layout(location = 0) in vec4 a_pos;
layout(location = 1) in vec4 a_normal;
layout(location = 2) in vec4 a_diffuse;
layout(location = 3) in vec4 a_specular;
layout(location = 4) in vec4 a_uv;
layout(location = 5) in vec4 a_uv2;
layout(location = 6) in vec4 a_proj;
out V { vec4 color; vec2 uv; vec2 uv2; vec2 uvB; vec2 uvM; vec2 uvE; vec2 uvEM; vec2 uvE2; vec2 uvX; float viewW; vec3 proj; vec2 grad;
    float atten; vec2 uvD; vec2 uvO; vec3 env; vec2 uvBump; vec3 senv; vec2 uvSM; vec2 uvT1; vec2 uvT2; } o;
bool has(int i) { return (vflags.x & (1 << i)) != 0; }
vec3 safeNormal(vec3 v) { float l = dot(v, v); return l < 1e-8 ? vec3(0.0) : v * inversesqrt(l); }
// a generated env vector: flags (normal, world, sphere), then the matrix's columns
vec3 genVec(int i, vec3 n, vec3 r)
{
    vec4 f = gen[i * 4];
    vec3 v = mix(r, n, f.x);
    v = mix(v, (c2w * vec4(v, 0.0)).xyz, f.y);
    v = vec3(dot(v, gen[i * 4 + 1].xyz), dot(v, gen[i * 4 + 2].xyz), dot(v, gen[i * 4 + 3].xyz));
    return mix(v, vec3(0.5 * v.x + 0.5, 0.5 - 0.5 * v.y, 0.0), f.z);
}
void main()
{
    vec4 local = vec4(has(0) ? a_pos.xyz : vec3(0.0), 1.0);
    vec4 normal = vec4(has(1) ? a_normal.xyz : vec3(0.0, 0.0, 1.0), 0.0);
    vec4 pos = m * local;
    gl_Position = pos;

    vec4 c = vec4(1.0);
    if (flags0.x == 1 && has(2))
        c = a_diffuse;
    else if (flags0.x == 2 && has(3))
        c = vec4(a_specular.rgb, 1.0);
    else if (flags0.x == 3)
        c = gcolor;
    else if (flags0.x == 4 && has(2))
        c = vec4(1.0, 1.0, 1.0, a_diffuse.a);
    if (flags0.y != 0)
    {
        vec3 wpos = (l2w * local).xyz;
        vec3 wn = safeNormal((l2w * normal).xyz);
        vec3 sum = amb.rgb;
        if (flags0.z != 0)
            sum += c.rgb;
        for (int k = 0; k < flags0.w; k++)
        {
            vec4 lp = lights[k * 5], ld = lights[k * 5 + 1], ls = lights[k * 5 + 2], lc = lights[k * 5 + 3], la = lights[k * 5 + 4];
            float a = 0.0;
            if (lp.w == 2.0)
                a = max(0.0, -dot(ld.xyz, wn)) * 1.75;
            else if (lp.w != 0.0)
            {
                vec3 l = lp.xyz - wpos;
                float d = length(l);
                if (d < ld.w && d > 0.0)
                    a = max(0.0, dot(l, wn) / d) / (la.x + la.y * d + la.z * d * d);
                // the d3d spot factor, with falloff 1
                if (lp.w == 4.0 && a > 0.0)
                {
                    float rho = -dot(l, ls.xyz) / d;
                    a *= rho <= lc.w ? 0.0 : (rho < ls.w ? (rho - lc.w) / (ls.w - lc.w) : 1.0);
                }
            }
            sum += lc.rgb * a;
        }
        c.rgb = min(sum, vec3(1.0));
    }
    o.color = c * tint;

    vec2 uv = has(4) ? a_uv.xy : vec2(0.0);
    vec2 uv2 = has(5) ? a_uv2.xy : vec2(0.0);
    o.uvT1 = vec2(0.0);
    o.uvT2 = vec2(0.0);
    if (flags1.x != 0)
    {
        uv2 = uv;
        uv = vec2(dot(local, terrain[0]), dot(local, terrain[1]));
        o.uvT1 = vec2(dot(local, terrain[2]), dot(local, terrain[3]));
        o.uvT2 = vec2(dot(local, terrain[4]), dot(local, terrain[5]));
    }
    vec3 pj = vec3(0.0);
    vec2 grad = vec2(0.0);
    float atten = 1.0;
    if (flags1.y == 1 && has(6))
    {
        pj = a_proj.xyz;
        uv = uv2;
    }
    else if (flags1.y == 2)
    {
        pj = vec3(dot(local, proj[0]), dot(local, proj[1]), dot(local, proj[2]));
        grad = vec2(dot(local, proj[3]), dot(local, proj[4]));
        if (flags1.z != 0)
            atten = max(0.0, -dot(safeNormal((l2w * normal).xyz), proj[5].xyz));
    }
    vec3 cpos = (l2c * local).xyz;
    vec3 cn = safeNormal((l2c * normal).xyz);
    vec3 inc = safeNormal(cpos);
    vec3 crefl = inc - cn * (2.0 * dot(inc, cn));
    o.env = flags2.x != 0 ? genVec(0, cn, crefl) : vec3(0.5, 0.5, 0.0);
    o.senv = flags2.y != 0 ? genVec(1, cn, crefl) : vec3(0.5, 0.5, 0.0);
    if (flags2.z != 0)
        uv = genVec(2, cn, crefl).xy;

    vec3 t = vec3(uv, 1.0);
    vec3 tBase = (flags2.w & 1) != 0 ? vec3(uv2, 1.0) : t;
    vec3 tSecond = (flags2.w & 2) != 0 ? vec3(uv2, 1.0) : t;
    vec3 tOuter = (flags2.w & 4) != 0 ? vec3(uv2, 1.0) : t;
    o.uv = vec2(dot(tBase, uvs[0].xyz), dot(tBase, uvs[1].xyz));
    o.uvB = vec2(dot(tSecond, uvs[2].xyz), dot(tSecond, uvs[3].xyz));
    o.uvM = vec2(dot(t, uvs[4].xyz), dot(t, uvs[5].xyz));
    o.uvE = vec2(dot(t, uvs[6].xyz), dot(t, uvs[7].xyz));
    o.uvEM = vec2(dot(t, uvs[8].xyz), dot(t, uvs[9].xyz));
    o.uvE2 = vec2(dot(t, uvs[10].xyz), dot(t, uvs[11].xyz));
    o.uvD = vec2(dot(t, uvs[12].xyz), dot(t, uvs[13].xyz));
    o.uvO = vec2(dot(t, uvs[14].xyz), dot(t, uvs[15].xyz));
    o.uvBump = vec2(dot(t, uvs[16].xyz), dot(t, uvs[17].xyz));
    o.uvSM = vec2(dot(t, uvs[18].xyz), dot(t, uvs[19].xyz));
    o.uvX = vec2(dot(tOuter, uvs[20].xyz), dot(tOuter, uvs[21].xyz));
    o.viewW = pos.w;
    o.uv2 = uv2;
    // modifiers apply before the per pixel divide, so they scale the homogeneous coordinate
    o.proj = vec3(dot(pj, uvs[0].xyz), dot(pj, uvs[1].xyz), pj.z);
    o.grad = grad;
    o.atten = atten;
}
)";

// the fixed function fragment work. its flags (FixedFlags) are uniforms in the general program, and constants in the
// programs made for each set of them (FixedVariant), where the compiler leaves out what a draw does not use: alpha
// testing above all, whose discard would otherwise keep every draw from testing depth before shading
const char* const GFixedFragment = R"(
layout(std140, binding = 2) uniform FU { ivec4 f[10]; vec4 g0; vec4 fogColor; vec4 g1; vec4 g2; vec4 color1; vec4 color2;
    vec4 emissive1; vec4 emissive2; vec4 modifierColor; };
#define alphaRef g0.x
#define combineScale g0.y
#define fogStart g0.z
#define fogEnd g0.w
#define maskConstant g1.x
#define bumpScale g1.y
#define lumaScale g1.z
#define lumaOffset g1.w
#define sBumpScale g2.x
#define sLumaScale g2.y
#define sLumaOffset g2.z
#define opacityConstant g2.w
layout(binding = 0) uniform sampler2D t;
layout(binding = 1) uniform sampler2D lm;
layout(binding = 2) uniform sampler2D t2;
layout(binding = 3) uniform sampler2D mt;
layout(binding = 4) uniform sampler2D et;
layout(binding = 5) uniform sampler2D emt;
layout(binding = 6) uniform sampler2D et2;
layout(binding = 7) uniform sampler2D xt;
layout(binding = 8) uniform sampler2D gt;
layout(binding = 9) uniform sampler2D dt;
layout(binding = 10) uniform sampler2D ot;
layout(binding = 11) uniform sampler2D det;
layout(binding = 12) uniform samplerCube dct;
layout(binding = 13) uniform sampler2D bt;
layout(binding = 14) uniform sampler2D sst;
layout(binding = 15) uniform samplerCube sct;
layout(binding = 16) uniform sampler2D smt;
layout(binding = 17) uniform sampler2D tl1;
layout(binding = 18) uniform sampler2D tl2;
layout(binding = 19) uniform sampler2D tm1;
layout(binding = 20) uniform sampler2D tm2;
in V { vec4 color; vec2 uv; vec2 uv2; vec2 uvB; vec2 uvM; vec2 uvE; vec2 uvEM; vec2 uvE2; vec2 uvX; float viewW; vec3 proj; vec2 grad;
    float atten; vec2 uvD; vec2 uvO; vec3 env; vec2 uvBump; vec3 senv; vec2 uvSM; vec2 uvT1; vec2 uvT2; } v;
out vec4 o_color;
vec3 fog(vec3 c)
{
    return mix(fogColor.rgb, c, clamp((fogEnd - v.viewW) / max(fogEnd - fogStart, 0.001), 0.0, 1.0));
}
vec4 sat(vec4 c)
{
    return clamp(c, 0.0, 1.0);
}
// a combiner's colour operation. m is its mask; a colour whose alpha scales the other is b for the last one
vec3 combine(int op, vec4 a, vec4 b, float m)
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
void main()
{
    if (projFB >= 0)
    {
        vec4 p = texture(t, v.proj.xy / v.proj.z);
        vec3 rgb = p.rgb;
        float alpha = p.a;
        if (hasBase != 0)
        {
            vec4 b = texture(t2, v.uvB);
            if (projBase == 1)
                rgb = p.rgb * b.rgb * 2.0;
            else if (projBase == 2)
                rgb = mix(b.rgb, p.rgb, p.a);
            else if (projBase == 4)
                rgb = p.rgb * b.rgb * 4.0;
        }
        // each fade is a stage of its own, by an alpha: the vertex's (a static projector's), the gradient's, that of
        // the surface under it, and the angle to the surface
        vec4 fade = vec4(v.color.a, hasGradient != 0 ? texture(gt, v.grad).a : 1.0, opacityMode == 1 ? texture(ot, v.uvO).a : 1.0, v.atten);
        for (int k = 0; k < 4; k++)
        {
            if (projFB == 2)
                alpha *= fade[k];
            else if (projFB == 3)
                rgb *= fade[k];
            else if (projFB != 4)
                rgb = mix(vec3(0.5), rgb, fade[k]);
            else if ((projFades & (1 << k)) != 0)
                rgb = clamp(rgb * fade[k] * 2.0, 0.0, 1.0);
        }
        vec4 result = vec4(rgb, alpha);
        if (useFog != 0)
            result.rgb = fog(result.rgb);
        if (alphaTest && result.a <= alphaRef)
            discard;
        o_color = result;
        return;
    }
    // the driver's texture stages in its order (d3ddrv 0x1000a310, 0x10013360, 0x100114e0): each one ends at one
    vec4 light = v.color;
    if (modulate2x == 1)
        light.rgb *= 2.0;
    vec4 c;
    if (combineOp >= 0)
    {
        vec4 a = color1, b = color2;
        if (hasTex != 0)
            a *= baseCube != 0 ? texture(dct, v.env) : texture(t, v.uv);
        if (hasBase != 0)
            b *= texture(t2, v.uvB);
        // the first input through the stages is the current colour, whose alpha the mask may be
        vec4 first = combineSwap != 0 ? b : a;
        if (maskSource == 3 && invertMask != 0)
            first.a = 1.0 - first.a;
        if (combineLight == 1)
            first = sat(first * light);
        if (combineSwap != 0)
            b = first;
        else
            a = first;
        float m = maskSource == 1 ? v.color.a : maskSource == 2 ? maskConstant : first.a;
        if (maskSource == 0)
        {
            m = hasMask != 0 ? texture(mt, v.uvM).a : 1.0;
            if (invertMask != 0)
                m = 1.0 - m;
        }
        c.rgb = combine(combineOp, a, b, m) * combineScale;
        switch (alphaOp)
        {
        case 1: c.a = a.a * b.a; break;
        case 2: c.a = a.a + b.a; break;
        case 3: c.a = a.a; break;
        case 4: c.a = b.a; break;
        case 5: c.a = mix(a.a, b.a, m); break;
        default: c.a = m; break;
        }
        c = sat(c);
        if (hasOuter != 0)
            c *= texture(xt, v.uvX);
        if (combineLight == 0)
            c.rgb *= light.rgb;
    }
    else if (hasTex != 0)
    {
        c = baseCube != 0 ? texture(dct, v.env) : texture(t, v.uv);
        if (particleMode == 2)
        {
            c = mix(c, texture(t, v.uv2), v.color.a);
            light.a = 1.0;
        }
        else if (particleMode == 1)
        {
            c = mix(v.color, c, v.color.a);
            light = vec4(vec3(modulate2x == 1 ? 2.0 : 1.0), 1.0);
        }
        else if (sMaskFromBase == 2)
            light.a = c.a;
        c *= light;
    }
    else
        c = light;
    c = sat(c);
    if (terrainWeight == 3 || (terrainWeight == 1 && terrainLayers > 0))
    {
        // up to three terrain layers a pass, each times its weight, summed under the vertex colour. as the passes of
        // one layer each, which add up the same sum
        // a layer's texture is read only where its weight is not zero, with the gradients taken outside the branch
        vec4 m = hasMask != 0 ? texture(mt, v.uv2) : vec4(1.0);
        float w0 = terrainWeight == 3 ? m.r : m.a;
        float w1 = terrainLayers > 0 ? (terrainWeight == 3 ? m.g : texture(tm1, v.uv2).a) : 0.0;
        float w2 = terrainLayers > 1 ? (terrainWeight == 3 ? m.b : texture(tm2, v.uv2).a) : 0.0;
        vec2 g0x = dFdx(v.uv), g0y = dFdy(v.uv), g1x = dFdx(v.uvT1), g1y = dFdy(v.uvT1), g2x = dFdx(v.uvT2), g2y = dFdy(v.uvT2);
        vec3 sum = vec3(0.0);
        if (w0 > 0.0)
            sum += textureGrad(t, v.uv, g0x, g0y).rgb * w0;
        if (w1 > 0.0)
            sum += textureGrad(tl1, v.uvT1, g1x, g1y).rgb * w1;
        if (w2 > 0.0)
            sum += textureGrad(tl2, v.uvT2, g2x, g2y).rgb * w2;
        c.rgb = light.rgb * sum;
    }
    else if (terrainWeight != 0 && hasMask != 0)
    {
        float w = texture(mt, v.uv2).a;
        if (terrainWeight == 1)
            c.rgb *= w;
        else
            c.a = terrainWeight == 4 ? texture(t, v.uv).a * w : w;
    }
    if (hasLightmap != 0)
        c.rgb *= texture(lm, v.uv2).rgb * (modulate2x == 2 ? 2.0 : 1.0);
    c = sat(c);
    // a shader's opacity replaces the alpha
    if (opacityMode == 1)
        c.a = texture(ot, v.uvO).a;
    else if (opacityMode == 2)
        c.a = opacityConstant;
    else if (opacityMode == 3)
        c.a = v.color.a;
    if (modifier == 1)
        c = sat(c * modifierColor);
    // a masked self illumination: over the colour here, or a pass of its own, which the stages after this one are in
    vec4 under = c;
    if (selfIllum != 0)
    {
        vec4 e = emissive1, e2 = emissive2;
        if (hasEmissive != 0)
            e *= texture(et, v.uvE);
        if (hasEmissive2 != 0)
            e2 *= texture(et2, v.uvE2);
        c = sat(vec4(combine(emissiveOp, e, e2, e.a), texture(emt, v.uvEM).a));
        if (selfIllum == 1)
            c.rgb = mix(under.rgb, c.rgb, c.a);
    }
    if (hasDetail != 0)
        c.rgb = clamp(c.rgb * texture(dt, v.uvD).rgb * 2.0, 0.0, 1.0);
    if (hasDEnv != 0)
    {
        // a bump map moves the env map's coordinates by its signed (du, dv) and scales it by its luminance
        vec4 b = hasBump != 0 ? texture(bt, v.uvBump) : vec4(0.0, 0.0, 0.0, 1.0);
        vec3 e = dEnvCube != 0 ? texture(dct, v.env).rgb : texture(det, v.env.xy + b.rg * bumpScale).rgb;
        if (bumpLuma != 0)
            e *= clamp(b.a * lumaScale + lumaOffset, 0.0, 1.0);
        c.rgb = clamp(dEnvOp == 1 ? c.rgb + e : c.rgb * e * 2.0, 0.0, 1.0);
    }
    if (hasSEnv != 0)
    {
        vec4 b = hasBump != 0 ? texture(bt, v.uvBump) : vec4(0.0, 0.0, 0.0, 1.0);
        vec3 e = sEnvCube != 0 ? texture(sct, v.senv).rgb : texture(sst, v.senv.xy + b.rg * sBumpScale).rgb;
        if (hasBump != 0)
            e *= clamp(b.a * sLumaScale + sLumaOffset, 0.0, 1.0);
        if (sOp == 0)
            e *= v.color.rgb;
        else if (sOp == 3)
            e *= v.color.rgb * 2.0;
        else if (sOp == 2)
        {
            float m = sMaskFromBase != 0 ? c.a : hasSMask != 0 ? texture(smt, v.uvSM).a : 1.0;
            e *= sMaskInvert != 0 ? 1.0 - m : m;
        }
        c.rgb = clamp(c.rgb + e, 0.0, 1.0);
    }
    if (selfIllum == 2)
        c = vec4(mix(under.rgb, c.rgb, c.a), under.a);
    else if (selfIllum >= 3)
    {
        // the two passes over the frame as one: blended by the opacity, or added
        float a = c.a * under.a;
        if (selfIllum == 4)
            c = vec4(mix(under.rgb, c.rgb, a), a);
        else
        {
            float covered = 1.0 - (1.0 - under.a) * (1.0 - a);
            c = vec4((under.rgb * under.a * (1.0 - a) + c.rgb * a) / max(covered, 0.0001), covered);
        }
    }
    if (modifier == 2)
        c = sat(c * modifierColor);
    if (useFog != 0)
        c.rgb = fog(c.rgb);
    if (alphaTest && c.a <= alphaRef)
        discard;
    o_color = c;
}
)";

// the fragment program's flags: each one's name and where FragmentUniforms::F keeps it
struct FFixedFlag
{
    const char* Name;
    int Row, Column;
};
const FFixedFlag GFixedFlags[] = {
    {"hasTex", 0, 0},
    {"hasLightmap", 0, 1},
    {"modulate2x", 0, 2},
    {"combineOp", 0, 3},
    {"alphaOp", 1, 0},
    {"invertMask", 1, 1},
    {"hasMask", 1, 2},
    {"useFog", 1, 3},
    {"selfIllum", 2, 0},
    {"emissiveOp", 2, 1},
    {"hasEmissive", 2, 2},
    {"hasEmissive2", 2, 3},
    {"projFB", 3, 0},
    {"projBase", 3, 1},
    {"hasGradient", 3, 2},
    {"hasBase", 3, 3},
    {"combineLight", 4, 0},
    {"terrainWeight", 4, 1},
    {"hasDetail", 4, 2},
    {"opacityMode", 4, 3},
    {"combineSwap", 5, 0},
    {"maskSource", 5, 1},
    {"particleMode", 5, 2},
    {"hasDEnv", 5, 3},
    {"dEnvCube", 6, 0},
    {"dEnvOp", 6, 1},
    {"hasBump", 6, 2},
    {"bumpLuma", 6, 3},
    {"hasSEnv", 7, 0},
    {"sEnvCube", 7, 1},
    {"sOp", 7, 2},
    {"hasSMask", 7, 3},
    {"sMaskFromBase", 8, 0},
    {"sMaskInvert", 8, 1},
    {"hasOuter", 8, 2},
    {"terrainLayers", 8, 3},
    {"modifier", 9, 0},
    {"baseCube", 9, 1},
    {"projFades", 9, 2},
};
constexpr int FixedFlagCount = sizeof(GFixedFlags) / sizeof(GFixedFlags[0]);

// mirror the shaders' uniform blocks, which use only 16 byte members so std140 adds no padding
struct VertexUniforms
{
    float Matrix[16];
    float Tint[4];
    float UV[22][4]; // u and v rows of each coordinate set's three by two matrix
    int Flags[4];    // x: the attributes present
};
struct WorkUniforms
{
    float L2W[16], L2C[16], C2W[16];
    float Eye[4], GlobalColor[4], Ambient[4];
    int Flags0[4], Flags1[4], Flags2[4];
    float Terrain[24], Proj[24], Gen[48], Lights[80 * 4];
};
struct FragmentUniforms
{
    int F[10][4];
    float G0[4], FogColor[4], G1[4], G2[4], Color1[4], Color2[4], Emissive1[4], Emissive2[4], ModifierColor[4];
};

// the coordinate sets in VertexUniforms::UV
enum { UVBase, UVSecond, UVMask, UVEmissive, UVEmissiveMask, UVEmissive2, UVDetail, UVOpacity, UVBump, UVSpecMask, UVOuter };

// the fixed function shader's texture units
enum
{
    UnitBase, UnitLightmap, UnitSecond, UnitMask, UnitEmissive, UnitEmissiveMask, UnitEmissive2, UnitOuter, UnitGradient,
    UnitDetail, UnitOpacity, UnitDiffuseEnv, UnitDiffuseEnvCube, UnitBump, UnitSpecEnv, UnitSpecEnvCube, UnitSpecMask,
    UnitTerrain1, UnitTerrain2, UnitTerrainMask1, UnitTerrainMask2, UnitCount
};

struct FTexture
{
    GLuint Name = 0;
    GLenum Target = GL_TEXTURE_2D;
    GLenum Format = 0;
    int Width = 0, Height = 0;
};

struct FBuffer
{
    GLuint Name = 0;
    int Bytes = 0;
};

struct FTarget
{
    FTexture Color;
    GLuint Depth = 0;
    bool bSharedDepth = false; // the back buffer's depth, as d3d shares one depth surface between targets its size
    GLuint Framebuffer = 0;
    int Width = 0, Height = 0;
    bool bCube = false;        // Color is a cube map, drawn a face at a time
    // the back buffer when it is multisampled: Framebuffer draws into MsColor and Depth, which have Samples samples,
    // and Resolve holds Color, which ResolveBack fills from them
    GLuint MsColor = 0;
    GLuint Resolve = 0;
    int Samples = 1;
};

struct FHwProgram
{
    GLuint Program = 0;
    unsigned Inputs = 0;
    GLint C = -1, Half = -1, Vts = -1, UC = -1, Ts = -1, Sg = -1, Bump = -1, ARef = -1;
};

bool GReady;
SDL_Window* GWindow;
SDL_GLContext GContext;

GLuint GFixedProgram;          // the general fixed function program, whose fragment flags are uniforms
GLuint GFixedVertexShader;     // kept to link the programs made for each set of flags
std::unordered_map<std::string, GLuint> GFixedVariants;
GLuint GFixedVao, GHwVao;
GLuint GSamplers[8]; // bit 0 clamps u, bit 1 clamps v, bit 2 takes the detail texture bias
constexpr int SamplerDetail = 4;
Sampling GSampling;
GLint GUniformAlign = 256;

FTarget GBack;              // the frame the game draws, shown scaled in the window
FTarget* GCurrentTarget;    // null for the back buffer
// the depth that render targets of the back buffer's size share: the back buffer's own, or with multisampling one
// of its size with one sample, since a multisampled depth cannot go with a target's colour
GLuint GTargetDepth;
int GSamplesWanted = 1;          // the client's FSAA level, from SetSamples
std::vector<int> GSampleCounts;  // the counts above one that both the colour and the depth format take
bool GBackResolved = true;       // Color holds what the multisampled frame has drawn so far
std::set<FTarget*> GTargets;
int GViewportX, GViewportY, GViewportW, GViewportH;
FTexture GEmpty, GEmptyCube;

GLuint GQueries[MaxQueries];
bool GQueryUsed[MaxQueries];

// AIWHA_GL_DEBUG: the backend call the driver's messages come from, the innermost one
const char* GGlCall = "none";
struct FGlCall
{
    const char* Saved;
    explicit FGlCall(const char* Name) : Saved(GGlCall) { GGlCall = Name; }
    ~FGlCall() { GGlCall = Saved; }
};

// per frame data in a ring of three parts, each reused once the gpu has finished the frame that last filled it
constexpr GLsizeiptr RingPart = 48 * 1024 * 1024;
constexpr int RingParts = 3;
GLuint GRing;
unsigned char* GRingMemory;
GLsync GRingFences[RingParts];
int GRingPart;
GLsizeiptr GRingHead;

// the last draw's vertex work, so a run of draws with the same lights uploads it once
WorkUniforms GLastWork;
GLintptr GLastWorkOffset = -1;

// the client's gamma, applied as the frame is shown (see SetGamma), and the program that applies it
float GGamma = 1.f;
GLuint GGammaProgram;
GLuint GGammaSampler;

const char* const GGammaVertex = R"(#version 450 core
out vec2 v_uv;
void main()
{
    // one triangle over the rectangle; the frame's first row is its top
    vec2 Corner = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(Corner * 2.0 - 1.0, 0.0, 1.0);
    v_uv = vec2(Corner.x, 1.0 - Corner.y);
}
)";

const char* const GGammaFragment = R"(#version 450 core
layout(binding = 0) uniform sampler2D u_frame;
uniform float u_power;
in vec2 v_uv;
out vec4 o_color;
void main()
{
    vec3 Color = texture(u_frame, v_uv).rgb;
    o_color = vec4(pow(Color, vec3(u_power)), 1.0);
}
)";

bool NoPresent()
{
    static const bool Value = getenv("AIWHA_NOPRESENT") != nullptr;
    return Value;
}

// copies bytes into this frame's part of the ring and gives their offset in it
GLintptr RingCopy(const void* Data, GLsizeiptr Bytes, GLsizeiptr Align)
{
    GLsizeiptr Offset = (GRingHead + Align - 1) / Align * Align;
    if (Offset + Bytes > RingPart)
    {
        // the frame outgrew its part: wait for the gpu to finish what it has, then start the part again
        static bool bWarned;
        if (!bWarned)
        {
            SDL_Log("opengl: a frame used more than %d MB of vertex and uniform data", static_cast<int>(RingPart >> 20));
            bWarned = true;
        }
        glFinish();
        GLastWorkOffset = -1;
        Offset = 0;
        if (Bytes > RingPart)
            return -1;
    }
    const GLintptr Base = static_cast<GLintptr>(GRingPart) * RingPart;
    memcpy(GRingMemory + Base + Offset, Data, static_cast<size_t>(Bytes));
    GRingHead = Offset + Bytes;
    return Base + Offset;
}

GLuint CompileShader(GLenum Type, const std::string& Source, const char* What)
{
    const GLuint Shader = glCreateShader(Type);
    const char* Text = Source.c_str();
    glShaderSource(Shader, 1, &Text, nullptr);
    glCompileShader(Shader);
    GLint Ok = 0;
    glGetShaderiv(Shader, GL_COMPILE_STATUS, &Ok);
    if (!Ok)
    {
        char Log[4096];
        glGetShaderInfoLog(Shader, sizeof(Log), nullptr, Log);
        SDL_Log("opengl: %s %s shader failed:\n%s", What, Type == GL_VERTEX_SHADER ? "vertex" : "fragment", Log);
        glDeleteShader(Shader);
        return 0;
    }
    return Shader;
}

// binds each a_iN to attribute N before linking, for the hardware shaders
GLuint LinkProgram(GLuint Vertex, GLuint Fragment, const char* What, bool bHwInputs)
{
    if (!Vertex || !Fragment)
        return 0;
    const GLuint Program = glCreateProgram();
    glAttachShader(Program, Vertex);
    glAttachShader(Program, Fragment);
    if (bHwInputs)
    {
        for (int i = 0; i < 16; i++)
            glBindAttribLocation(Program, i, ("a_i" + std::to_string(i)).c_str());
    }
    glLinkProgram(Program);
    glDeleteShader(Vertex);
    glDeleteShader(Fragment);
    GLint Ok = 0;
    glGetProgramiv(Program, GL_LINK_STATUS, &Ok);
    if (!Ok)
    {
        char Log[4096];
        glGetProgramInfoLog(Program, sizeof(Log), nullptr, Log);
        SDL_Log("opengl: %s program failed:\n%s", What, Log);
        return 0;
    }
    return Program;
}

// the fixed function fragment program's text: with Flags null its flags read the uniforms, otherwise each is the
// constant Flags gives (FragmentUniforms::F's values), and alpha testing is on when Flags[FixedFlagCount] is
std::string FixedFragmentText(const int* Flags)
{
    std::string Text = "#version 450 core\n";
    char Line[128];
    for (int i = 0; i < FixedFlagCount; i++)
    {
        if (Flags)
            snprintf(Line, sizeof(Line), "#define %s (%d)\n", GFixedFlags[i].Name, Flags[i]);
        else
            snprintf(Line, sizeof(Line), "#define %s f[%d].%c\n", GFixedFlags[i].Name, GFixedFlags[i].Row, "xyzw"[GFixedFlags[i].Column]);
        Text += Line;
    }
    Text += Flags ? (Flags[FixedFlagCount] ? "#define alphaTest true\n" : "#define alphaTest false\n") : "#define alphaTest (alphaRef >= 0.0)\n";
    return Text + GFixedFragment;
}

// a fixed function program from the kept vertex shader and this fragment text
GLuint LinkFixed(const std::string& FragmentText, const char* What)
{
    const GLuint Fragment = CompileShader(GL_FRAGMENT_SHADER, FragmentText, What);
    if (!GFixedVertexShader || !Fragment)
        return 0;
    const GLuint Program = glCreateProgram();
    glAttachShader(Program, GFixedVertexShader);
    glAttachShader(Program, Fragment);
    glLinkProgram(Program);
    glDetachShader(Program, GFixedVertexShader);
    glDetachShader(Program, Fragment);
    glDeleteShader(Fragment);
    GLint Ok = 0;
    glGetProgramiv(Program, GL_LINK_STATUS, &Ok);
    if (!Ok)
    {
        char Log[4096];
        glGetProgramInfoLog(Program, sizeof(Log), nullptr, Log);
        SDL_Log("opengl: %s program failed:\n%s", What, Log);
        glDeleteProgram(Program);
        return 0;
    }
    return Program;
}

// the program for a draw's fragment flags, made the first time they are seen; the general program when it cannot
// be made. dev aid: AIWHA_GL_UBER draws everything with the general program, and AIWHA_GL_UBER=ab with it every
// other frame, so that frames of a paused game can be compared.
int GFrameNumber;
GLuint FixedProgramFor(const FragmentUniforms& FU)
{
    static const char* Uber = getenv("AIWHA_GL_UBER");
    if (Uber && (strcmp(Uber, "ab") != 0 || (GFrameNumber & 1)))
        return GFixedProgram;
    int Flags[FixedFlagCount + 1];
    char Key[FixedFlagCount + 1];
    for (int i = 0; i < FixedFlagCount; i++)
    {
        Flags[i] = FU.F[GFixedFlags[i].Row][GFixedFlags[i].Column];
        Key[i] = static_cast<char>(Flags[i]);
    }
    Flags[FixedFlagCount] = FU.G0[0] >= 0.f;
    Key[FixedFlagCount] = static_cast<char>(Flags[FixedFlagCount]);
    GLuint& Program = GFixedVariants[std::string(Key, sizeof(Key))];
    if (!Program)
    {
        Program = LinkFixed(FixedFragmentText(Flags), "fixed function variant");
        if (!Program)
            Program = GFixedProgram;
        const size_t Count = GFixedVariants.size();
        if ((Count & (Count - 1)) == 0 && Count >= 64)
            SDL_Log("opengl: %d fixed function programs", static_cast<int>(Count));
    }
    return Program;
}

const char* DebugSourceName(GLenum Source)
{
    switch (Source)
    {
    case GL_DEBUG_SOURCE_API: return "api";
    case GL_DEBUG_SOURCE_WINDOW_SYSTEM: return "window system";
    case GL_DEBUG_SOURCE_SHADER_COMPILER: return "shader compiler";
    case GL_DEBUG_SOURCE_THIRD_PARTY: return "third party";
    case GL_DEBUG_SOURCE_APPLICATION: return "application";
    default: return "other";
    }
}

const char* DebugTypeName(GLenum Type)
{
    switch (Type)
    {
    case GL_DEBUG_TYPE_ERROR: return "error";
    case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR: return "deprecated";
    case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR: return "undefined behaviour";
    case GL_DEBUG_TYPE_PORTABILITY: return "portability";
    case GL_DEBUG_TYPE_PERFORMANCE: return "performance";
    case GL_DEBUG_TYPE_MARKER: return "marker";
    case GL_DEBUG_TYPE_PUSH_GROUP: return "push group";
    case GL_DEBUG_TYPE_POP_GROUP: return "pop group";
    default: return "other";
    }
}

const char* DebugSeverityName(GLenum Severity)
{
    switch (Severity)
    {
    case GL_DEBUG_SEVERITY_HIGH: return "high";
    case GL_DEBUG_SEVERITY_MEDIUM: return "medium";
    case GL_DEBUG_SEVERITY_LOW: return "low";
    default: return "notification";
    }
}

// every message, with the frame and the backend call it came from (the output is synchronous, so the call is the
// one that caused it). a message that repeats is logged 20 times, then every 1000th time with its count.
void GLAPIENTRY DebugMessage(GLenum Source, GLenum Type, GLuint Id, GLenum Severity, GLsizei, const GLchar* Message, const void*)
{
    static std::unordered_map<std::string, unsigned> Seen;
    const std::string Text = Message ? Message : "";
    const unsigned Count = ++Seen[std::to_string(Source) + ' ' + std::to_string(Type) + ' ' + std::to_string(Id) + ' ' + Text];
    if (Count > 20 && Count % 1000)
        return;
    char Repeat[48] = "";
    if (Count > 1)
        snprintf(Repeat, sizeof(Repeat), ", seen %u times", Count);
    SDL_Log("opengl debug: frame %d, in %s: %s, %s, %s, id %u%s: %s", GFrameNumber, GGlCall, DebugSourceName(Source),
        DebugTypeName(Type), DebugSeverityName(Severity), Id, Repeat, Text.c_str());
}

GLuint MakeDepth(int Width, int Height)
{
    GLuint Depth;
    glCreateRenderbuffers(1, &Depth);
    glNamedRenderbufferStorage(Depth, GL_DEPTH32F_STENCIL8, Width, Height);
    return Depth;
}

void MakeColor(FTexture& Color, int Width, int Height)
{
    glCreateTextures(GL_TEXTURE_2D, 1, &Color.Name);
    glTextureStorage2D(Color.Name, 1, GL_RGBA8, Width, Height);
    Color.Target = GL_TEXTURE_2D;
    Color.Format = GL_RGBA8;
    Color.Width = Width;
    Color.Height = Height;
}

void AttachTarget(FTarget& Target)
{
    if (!Target.Framebuffer)
        glCreateFramebuffers(1, &Target.Framebuffer);
    glNamedFramebufferTexture(Target.Framebuffer, GL_COLOR_ATTACHMENT0, Target.Color.Name, 0);
    glNamedFramebufferRenderbuffer(Target.Framebuffer, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, Target.Depth);
    const GLenum Status = glCheckNamedFramebufferStatus(Target.Framebuffer, GL_FRAMEBUFFER);
    if (Status != GL_FRAMEBUFFER_COMPLETE)
        SDL_Log("opengl: render target %dx%d incomplete (0x%x)", Target.Width, Target.Height, Status);
}

void MakeTargetTextures(FTarget& Target, int Width, int Height)
{
    Target.Width = Width;
    Target.Height = Height;
    if (Target.bCube)
    {
        // a cube target's faces are square, and it keeps its own depth
        glCreateTextures(GL_TEXTURE_CUBE_MAP, 1, &Target.Color.Name);
        glTextureStorage2D(Target.Color.Name, 1, GL_RGBA8, Width, Width);
        Target.Color.Target = GL_TEXTURE_CUBE_MAP;
        Target.Color.Format = GL_RGBA8;
        Target.Color.Width = Target.Color.Height = Width;
        Target.bSharedDepth = false;
        Target.Depth = MakeDepth(Width, Width);
        if (!Target.Framebuffer)
            glCreateFramebuffers(1, &Target.Framebuffer);
        glNamedFramebufferTextureLayer(Target.Framebuffer, GL_COLOR_ATTACHMENT0, Target.Color.Name, 0, 0);
        glNamedFramebufferRenderbuffer(Target.Framebuffer, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, Target.Depth);
        return;
    }
    MakeColor(Target.Color, Width, Height);
    Target.bSharedDepth = &Target != &GBack && Width == GBack.Width && Height == GBack.Height && GTargetDepth;
    Target.Depth = Target.bSharedDepth ? GTargetDepth : MakeDepth(Width, Height);
    AttachTarget(Target);
}

void FreeTargetTextures(FTarget& Target)
{
    glDeleteTextures(1, &Target.Color.Name);
    Target.Color.Name = 0;
    if (!Target.bSharedDepth)
        glDeleteRenderbuffers(1, &Target.Depth);
    Target.Depth = 0;
}

int BackSamples()
{
    if (GSamplesWanted < 2)
        return 1;
    return std::find(GSampleCounts.begin(), GSampleCounts.end(), GSamplesWanted) != GSampleCounts.end() ? GSamplesWanted : 1;
}

// the back buffer at a size and GSamplesWanted's count: with one sample its framebuffer draws straight into Color,
// otherwise into multisampled buffers that ResolveBack copies into Color
void MakeBack(int Width, int Height)
{
    GBack.Width = Width;
    GBack.Height = Height;
    MakeColor(GBack.Color, Width, Height);
    if (!GBack.Framebuffer)
        glCreateFramebuffers(1, &GBack.Framebuffer);
    GBack.Samples = BackSamples();
    if (GBack.Samples > 1)
    {
        glCreateRenderbuffers(1, &GBack.MsColor);
        glNamedRenderbufferStorageMultisample(GBack.MsColor, GBack.Samples, GL_RGBA8, Width, Height);
        glCreateRenderbuffers(1, &GBack.Depth);
        glNamedRenderbufferStorageMultisample(GBack.Depth, GBack.Samples, GL_DEPTH32F_STENCIL8, Width, Height);
        glNamedFramebufferRenderbuffer(GBack.Framebuffer, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, GBack.MsColor);
        glNamedFramebufferRenderbuffer(GBack.Framebuffer, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, GBack.Depth);
        if (!GBack.Resolve)
            glCreateFramebuffers(1, &GBack.Resolve);
        glNamedFramebufferTexture(GBack.Resolve, GL_COLOR_ATTACHMENT0, GBack.Color.Name, 0);
        GTargetDepth = MakeDepth(Width, Height);
        const GLenum Status = glCheckNamedFramebufferStatus(GBack.Framebuffer, GL_FRAMEBUFFER);
        if (Status != GL_FRAMEBUFFER_COMPLETE)
            SDL_Log("opengl: the %dx%d frame with %d samples is incomplete (0x%x)", Width, Height, GBack.Samples, Status);
        SDL_Log("opengl: the frame is %dx%d with %d samples", Width, Height, GBack.Samples);
    }
    else
    {
        GBack.Depth = MakeDepth(Width, Height);
        GTargetDepth = GBack.Depth;
        AttachTarget(GBack);
    }
    GBackResolved = true;
}

void FreeBack()
{
    glDeleteTextures(1, &GBack.Color.Name);
    GBack.Color.Name = 0;
    if (GTargetDepth != GBack.Depth)
        glDeleteRenderbuffers(1, &GTargetDepth);
    glDeleteRenderbuffers(1, &GBack.Depth);
    glDeleteRenderbuffers(1, &GBack.MsColor);
    GBack.Depth = GBack.MsColor = GTargetDepth = 0;
}

// the back buffer made again at a size and sample count. targets that shared its depth get the new one when they
// are its size, or their own.
void RemakeBack(int Width, int Height)
{
    FreeBack();
    MakeBack(Width, Height);
    for (FTarget* Target : GTargets)
    {
        if (Target->bCube || (!Target->bSharedDepth && !(Target->Width == Width && Target->Height == Height)))
            continue;
        if (!Target->bSharedDepth)
            glDeleteRenderbuffers(1, &Target->Depth);
        Target->bSharedDepth = Target->Width == Width && Target->Height == Height;
        Target->Depth = Target->bSharedDepth ? GTargetDepth : MakeDepth(Target->Width, Target->Height);
        AttachTarget(*Target);
    }
}

// the framebuffer whose first colour attachment holds the back buffer's image once it is resolved
GLuint BackImageFramebuffer()
{
    return GBack.Samples > 1 ? GBack.Resolve : GBack.Framebuffer;
}

// copies the multisampled frame into its colour texture, once for what was drawn since the last copy
void ResolveBack()
{
    if (GBack.Samples <= 1 || GBackResolved)
        return;
    glBlitNamedFramebuffer(GBack.Framebuffer, GBack.Resolve, 0, 0, GBack.Width, GBack.Height, 0, 0, GBack.Width, GBack.Height, GL_COLOR_BUFFER_BIT,
        GL_NEAREST);
    GBackResolved = true;
}

void BindTarget(FTarget* Target)
{
    GCurrentTarget = Target;
    glBindFramebuffer(GL_FRAMEBUFFER, Target ? Target->Framebuffer : GBack.Framebuffer);
}

// a draw or clear into the back buffer leaves its colour texture behind until the next resolve
void MarkDrawn()
{
    if (!GCurrentTarget)
        GBackResolved = false;
}

GLenum Primitive(Prim P)
{
    switch (P)
    {
    case Prim::Points: return GL_POINTS;
    case Prim::Lines: return GL_LINES;
    case Prim::LineStrip: return GL_LINE_STRIP;
    case Prim::TriangleStrip: return GL_TRIANGLE_STRIP;
    default: return GL_TRIANGLES;
    }
}

GLenum StencilCompare(int Value)
{
    switch (Value)
    {
    case 1: return GL_NEVER;
    case 2: return GL_LESS;
    case 3: return GL_EQUAL;
    case 4: return GL_LEQUAL;
    case 5: return GL_GREATER;
    case 6: return GL_NOTEQUAL;
    case 7: return GL_GEQUAL;
    default: return GL_ALWAYS;
    }
}

GLenum StencilOperation(int Value)
{
    switch (Value)
    {
    case 2: return GL_ZERO;
    case 3: return GL_REPLACE;
    case 4: return GL_INCR;
    case 5: return GL_DECR;
    case 6: return GL_INVERT;
    case 7: return GL_INCR_WRAP;
    case 8: return GL_DECR_WRAP;
    default: return GL_KEEP;
    }
}

GLenum HwBlendFactor(int Value)
{
    switch (Value)
    {
    case 1: return GL_ZERO;
    case 3: return GL_SRC_COLOR;
    case 4: return GL_ONE_MINUS_SRC_COLOR;
    case 5: return GL_SRC_ALPHA;
    case 6: return GL_ONE_MINUS_SRC_ALPHA;
    case 7: return GL_DST_ALPHA;
    case 8: return GL_ONE_MINUS_DST_ALPHA;
    case 9: return GL_DST_COLOR;
    case 10: return GL_ONE_MINUS_DST_COLOR;
    case 11: return GL_SRC_ALPHA_SATURATE;
    default: return GL_ONE;
    }
}

// d3d's fill mode: a shader's Wireframe draws the triangles' edges alone
bool GWire;
void SetFillMode(bool Wire)
{
    if (Wire != GWire)
    {
        GWire = Wire;
        glPolygonMode(GL_FRONT_AND_BACK, Wire ? GL_LINE : GL_FILL);
    }
}

// depth, stencil, cull and bias, which both kinds of draw set from a DrawState
void ApplyDepthState(const DrawState& S)
{
    glViewport(GViewportX, GViewportY, GViewportW, GViewportH);
    // gl writes depth only with the test on, so no test is a test that always passes
    glDepthFunc(S.DepthTest ? GL_LEQUAL : GL_ALWAYS);
    glDepthMask(S.DepthWrite ? GL_TRUE : GL_FALSE);
    glStencilFunc(StencilCompare(S.StencilTest), static_cast<GLint>(S.StencilRef & 0xff), S.StencilMask & 0xff);
    glStencilOp(StencilOperation(S.StencilFail), StencilOperation(S.StencilZFail), StencilOperation(S.StencilPass));
    glStencilMask(S.StencilWriteMask & 0xff);
    SetFillMode(S.Wireframe);
    if (S.Cull == 0)
        glDisable(GL_CULL_FACE);
    else
    {
        // as the metal backend: the back is culled, and the front is counter clockwise unless the engine says otherwise
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glFrontFace(S.Cull == 2 ? GL_CW : GL_CCW);
    }
    // pulls decals and projectors toward the camera, as the xbox z bias does
    if (S.ZBias)
    {
        glEnable(GL_POLYGON_OFFSET_FILL);
        glEnable(GL_POLYGON_OFFSET_LINE);
        glEnable(GL_POLYGON_OFFSET_POINT);
        // the slope covers a surface seen at an angle. the constant is for one that faces the view: the fixed and the
        // hardware shader programs put the same vertex up to a few dozen depth steps apart. 64 steps are a tenth of a
        // unit at 600 units, and three at 3000.
        glPolygonOffset(-1.f, -64.f * static_cast<float>(S.ZBias));
    }
    else
    {
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDisable(GL_POLYGON_OFFSET_LINE);
        glDisable(GL_POLYGON_OFFSET_POINT);
    }
}

void ApplyBlend(Blend Mode)
{
    if (Mode == Blend::Opaque)
    {
        glDisable(GL_BLEND);
        return;
    }
    glEnable(GL_BLEND);
    switch (Mode)
    {
    case Blend::Alpha: glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
    case Blend::Add: glBlendFunc(GL_ONE, GL_ONE); break;
    case Blend::Modulate: glBlendFunc(GL_DST_COLOR, GL_ZERO); break;
    case Blend::Modulate2X: glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR); break;
    case Blend::Premultiplied: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
    case Blend::Invisible: glBlendFunc(GL_ZERO, GL_ONE); break;
    case Blend::Darken: glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR); break;
    case Blend::Screen: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR); break;
    case Blend::AlphaAdd: glBlendFunc(GL_SRC_ALPHA, GL_ONE); break;
    default: glBlendFunc(GL_ONE, GL_ZERO); break;
    }
}

GLuint TextureName(void* Handle)
{
    return Handle ? static_cast<FTexture*>(Handle)->Name : 0;
}

void SplitUV(const float UV[6], float U[4], float V[4])
{
    U[0] = UV[0]; U[1] = UV[2]; U[2] = UV[4]; U[3] = 0.f;
    V[0] = UV[1]; V[1] = UV[3]; V[2] = UV[5]; V[3] = 0.f;
}

// dev aid: AIWHA_DUMP_DIR writes every 30th frame as a ppm, or every AIWHA_DUMP_EVERY, or on request
void DumpFrame()
{
    static const char* Dir = getenv("AIWHA_DUMP_DIR");
    static int Frame = 0;
    static const int Every = getenv("AIWHA_DUMP_EVERY") ? std::max(1, atoi(getenv("AIWHA_DUMP_EVERY"))) : 30;
    const int Index = Frame++;
    if (!Dir || (Index % Every && !GMetalDumpRequest))
        return;
    GMetalDumpRequest = false;
    const int Width = GBack.Width, Height = GBack.Height;
    std::vector<unsigned char> Pixels(static_cast<size_t>(Width) * Height * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glGetTextureImage(GBack.Color.Name, 0, GL_RGB, GL_UNSIGNED_BYTE, static_cast<GLsizei>(Pixels.size()), Pixels.data());
    // as the frame is shown
    if (GGamma != 1.f)
    {
        unsigned char Ramp[256];
        for (int i = 0; i < 256; i++)
            Ramp[i] = static_cast<unsigned char>(std::lround(std::pow(i / 255.0, 1.0 / GGamma) * 255.0));
        for (unsigned char& Value : Pixels)
            Value = Ramp[Value];
    }
    char Path[1024];
    snprintf(Path, sizeof(Path), "%s/frame%05d.ppm", Dir, Index);
    if (FILE* File = fopen(Path, "wb"))
    {
        fprintf(File, "P6\n%d %d\n255\n", Width, Height);
        fwrite(Pixels.data(), 1, Pixels.size(), File);
        fclose(File);
    }
}

void Present()
{
    int WindowW = 0, WindowH = 0;
    SDL_GetWindowSizeInPixels(GWindow, &WindowW, &WindowH);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glViewport(0, 0, WindowW, WindowH);
    glClearColor(0.f, 0.f, 0.f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
    int X, Y, W, H;
    sdl::ImageRect(WindowW, WindowH, X, Y, W, H);
    if (GGamma == 1.f || !GGammaProgram)
    {
        // the window's framebuffer has its first row at the bottom, so the image's top row goes to the rectangle's top
        glBlitNamedFramebuffer(BackImageFramebuffer(), 0, 0, 0, GBack.Width, GBack.Height, X, WindowH - Y, X + W, WindowH - Y - H,
            GL_COLOR_BUFFER_BIT, W == GBack.Width && H == GBack.Height ? GL_NEAREST : GL_LINEAR);
    }
    else
    {
        // the gamma is drawn into the rectangle, as d3ddrv's ramp raised each channel to 1 / gamma
        glViewport(X, WindowH - Y - H, W, H);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_STENCIL_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        SetFillMode(false);
        glUseProgram(GGammaProgram);
        glProgramUniform1f(GGammaProgram, glGetUniformLocation(GGammaProgram, "u_power"), 1.f / GGamma);
        glBindTextureUnit(0, GBack.Color.Name);
        glBindSampler(0, GGammaSampler);
        glBindVertexArray(GFixedVao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_STENCIL_TEST);
    }
    SDL_GL_SwapWindow(GWindow);
}

GLenum InternalFormat(Format F)
{
    switch (F)
    {
    case Format::DXT1: return GL_COMPRESSED_RGBA_S3TC_DXT1_EXT;
    case Format::DXT3: return GL_COMPRESSED_RGBA_S3TC_DXT3_EXT;
    case Format::DXT5: return GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
    case Format::V8U8: return GL_RG8_SNORM;
    case Format::RGBA8Snorm: return GL_RGBA8_SNORM;
    default: return GL_RGBA8;
    }
}

int BlockBytes(GLenum Internal)
{
    return Internal == GL_COMPRESSED_RGBA_S3TC_DXT1_EXT ? 8
        : Internal == GL_COMPRESSED_RGBA_S3TC_DXT3_EXT || Internal == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT ? 16 : 0;
}

// the layer is the cube face, or -1 for a 2d texture
void Upload(FTexture* Texture, int Mip, int Layer, int Width, int Height, const void* Data, int BytesPerRow)
{
    if (!Texture || !Data)
        return;
    const int Block = BlockBytes(Texture->Format);
    if (Block)
    {
        // a block row at a time when the rows are padded
        const int Row = (Width + 3) / 4 * Block;
        const int Rows = (Height + 3) / 4;
        std::vector<unsigned char> Packed;
        const unsigned char* Source = static_cast<const unsigned char*>(Data);
        if (BytesPerRow != Row)
        {
            Packed.resize(static_cast<size_t>(Row) * Rows);
            for (int y = 0; y < Rows; y++)
                memcpy(&Packed[static_cast<size_t>(y) * Row], Source + static_cast<size_t>(y) * BytesPerRow, Row);
            Source = Packed.data();
        }
        if (Layer < 0)
            glCompressedTextureSubImage2D(Texture->Name, Mip, 0, 0, Width, Height, Texture->Format, Row * Rows, Source);
        else
            glCompressedTextureSubImage3D(Texture->Name, Mip, 0, 0, Layer, Width, Height, 1, Texture->Format, Row * Rows, Source);
        return;
    }
    GLenum Layout = GL_BGRA, Type = GL_UNSIGNED_BYTE;
    int TexelBytes = 4;
    if (Texture->Format == GL_RG8_SNORM)
    {
        Layout = GL_RG;
        Type = GL_BYTE;
        TexelBytes = 2;
    }
    else if (Texture->Format == GL_RGBA8_SNORM)
    {
        Layout = GL_RGBA;
        Type = GL_BYTE;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, BytesPerRow / TexelBytes);
    if (Layer < 0)
        glTextureSubImage2D(Texture->Name, Mip, 0, 0, Width, Height, Layout, Type, Data);
    else
        glTextureSubImage3D(Texture->Name, Mip, 0, 0, Layer, Width, Height, 1, Layout, Type, Data);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

void MakeEmptyTextures()
{
    const uint32_t Black = 0xff000000;
    glCreateTextures(GL_TEXTURE_2D, 1, &GEmpty.Name);
    glTextureStorage2D(GEmpty.Name, 1, GL_RGBA8, 1, 1);
    GEmpty.Format = GL_RGBA8;
    GEmpty.Width = GEmpty.Height = 1;
    Upload(&GEmpty, 0, -1, 1, 1, &Black, 4);
    glCreateTextures(GL_TEXTURE_CUBE_MAP, 1, &GEmptyCube.Name);
    glTextureStorage2D(GEmptyCube.Name, 1, GL_RGBA8, 1, 1);
    GEmptyCube.Target = GL_TEXTURE_CUBE_MAP;
    GEmptyCube.Format = GL_RGBA8;
    GEmptyCube.Width = GEmptyCube.Height = 1;
    for (int Face = 0; Face < 6; Face++)
        Upload(&GEmptyCube, 0, Face, 1, 1, &Black, 4);
}

}

// the samplers as GSampling says, after pc d3ddrv's SetRes (0x10018c90): linear minification and magnification, or
// anisotropic when LevelOfAnisotropy is above 1 (held to what the card takes); the linear mip filter when
// UseTrilinear is set, the nearest mip otherwise; and the mip lod bias, DetailTexMipBias for detail stages
// (0x10010360) and DefaultTexMipBias for every other (0x1001ed70)
void ApplySampling()
{
    GLfloat MaxAnisotropy = 1.f;
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &MaxAnisotropy);
    float Anisotropy = static_cast<float>(GSampling.Anisotropy);
    // dev aid: AIWHA_ANISOTROPY overrides LevelOfAnisotropy
    if (const char* Text = getenv("AIWHA_ANISOTROPY"))
        Anisotropy = static_cast<float>(atoi(Text));
    Anisotropy = Anisotropy < 1.f ? 1.f : (Anisotropy > MaxAnisotropy ? MaxAnisotropy : Anisotropy);
    for (int i = 0; i < 8; i++)
    {
        glSamplerParameteri(GSamplers[i], GL_TEXTURE_MIN_FILTER, GSampling.Trilinear ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST);
        glSamplerParameteri(GSamplers[i], GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glSamplerParameteri(GSamplers[i], GL_TEXTURE_WRAP_S, (i & 1) ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        glSamplerParameteri(GSamplers[i], GL_TEXTURE_WRAP_T, (i & 2) ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        // a driver without anisotropic filtering reports no maximum, and the parameter would be an error
        if (MaxAnisotropy > 1.f)
            glSamplerParameterf(GSamplers[i], GL_TEXTURE_MAX_ANISOTROPY, Anisotropy);
        glSamplerParameterf(GSamplers[i], GL_TEXTURE_LOD_BIAS, (i & SamplerDetail) ? GSampling.DetailBias : GSampling.DefaultBias);
    }
}

void Open(int width, int height)
{
    FGlCall Call("Open");
    GWindow = sdl::OpenWindow(width, height);
    if (!GWindow)
        return;
    GContext = SDL_GL_CreateContext(GWindow);
    if (!GContext)
    {
        SDL_Log("opengl: no 4.5 core context: %s", SDL_GetError());
        return;
    }
    if (!LoadFunctions())
        return;
    SDL_Log("opengl: %s, %s", reinterpret_cast<const char*>(glGetString(GL_RENDERER)), reinterpret_cast<const char*>(glGetString(GL_VERSION)));
    // dev aid: AIWHA_GL_DEBUG=1 asks for a debug context (src/Port/SDL/SdlApp.cpp) and logs every message the driver
    // gives, notifications too, as each call makes it
    if (getenv("AIWHA_GL_DEBUG"))
    {
        GLint ContextFlags = 0;
        glGetIntegerv(GL_CONTEXT_FLAGS, &ContextFlags);
        SDL_Log("opengl: debug output on, %s", (ContextFlags & GL_CONTEXT_FLAG_DEBUG_BIT) ? "in a debug context" : "but the context is not a debug one");
        glEnable(GL_DEBUG_OUTPUT);
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        glDebugMessageCallback(DebugMessage, nullptr);
        glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, nullptr, GL_TRUE);
        // one message of its own, so a log without others shows the output works
        glDebugMessageInsert(GL_DEBUG_SOURCE_APPLICATION, GL_DEBUG_TYPE_MARKER, 1, GL_DEBUG_SEVERITY_NOTIFICATION, -1, "debug output works");
    }
    GLint Units = 0;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &Units);
    if (Units < UnitCount)
        SDL_Log("opengl: %d texture units, and the fixed function shader wants %d", Units, static_cast<int>(UnitCount));
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &GUniformAlign);

    glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE);
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_STENCIL_TEST);

    GFixedVertexShader = CompileShader(GL_VERTEX_SHADER, GFixedVertex, "fixed function");
    GFixedProgram = LinkFixed(FixedFragmentText(nullptr), "fixed function");
    if (!GFixedProgram)
        return;
    glCreateVertexArrays(1, &GFixedVao);
    glCreateVertexArrays(1, &GHwVao);
    GGammaProgram = LinkProgram(CompileShader(GL_VERTEX_SHADER, GGammaVertex, "gamma"), CompileShader(GL_FRAGMENT_SHADER, GGammaFragment, "gamma"),
        "gamma", false);
    glCreateSamplers(1, &GGammaSampler);
    glSamplerParameteri(GGammaSampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(GGammaSampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(GGammaSampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(GGammaSampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glCreateSamplers(8, GSamplers);
    ApplySampling();

    glCreateBuffers(1, &GRing);
    const GLbitfield Flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
    glNamedBufferStorage(GRing, RingPart * RingParts, nullptr, Flags);
    GRingMemory = static_cast<unsigned char*>(glMapNamedBufferRange(GRing, 0, RingPart * RingParts, Flags));
    if (!GRingMemory)
    {
        SDL_Log("opengl: could not map the frame buffer ring");
        return;
    }
    glCreateQueries(GL_SAMPLES_PASSED, MaxQueries, GQueries);
    MakeEmptyTextures();

    // the sample counts the frame can have: those the colour and the depth format both take as renderbuffers
    {
        std::vector<int> Lists[2];
        const GLenum Formats[2] = {GL_RGBA8, GL_DEPTH32F_STENCIL8};
        for (int f = 0; f < 2; f++)
        {
            GLint Count = 0;
            glGetInternalformativ(GL_RENDERBUFFER, Formats[f], GL_NUM_SAMPLE_COUNTS, 1, &Count);
            Lists[f].resize(static_cast<size_t>(std::max(Count, 0)));
            if (Count > 0)
                glGetInternalformativ(GL_RENDERBUFFER, Formats[f], GL_SAMPLES, Count, Lists[f].data());
        }
        for (int Samples : Lists[0])
            if (Samples > 1 && std::find(Lists[1].begin(), Lists[1].end(), Samples) != Lists[1].end())
                GSampleCounts.push_back(Samples);
    }
    MakeBack(width, height);
    BindTarget(nullptr);
    SetViewport(0, 0, width, height);
    GReady = true;
}

void Resize(int width, int height)
{
    FGlCall Call("Resize");
    if (!GReady || (width == GBack.Width && height == GBack.Height))
        return;
    RemakeBack(width, height);
    BindTarget(GCurrentTarget);
    sdl::SetImageSize(width, height);
}

void SetFullscreen(bool fullscreen) { sdl::SetFullscreen(fullscreen); }
bool IsFullscreen() { return sdl::IsFullscreen(); }

void SetVSync(bool vsync)
{
    FGlCall Call("SetVSync");
    if (GReady && !NoPresent())
        SDL_GL_SetSwapInterval(vsync ? 1 : 0);
}

void SetGamma(float gamma) { GGamma = gamma > 0.f ? gamma : 1.f; }

void SetSampling(const Sampling& sampling)
{
    FGlCall Call("SetSampling");
    GSampling = sampling;
    if (GReady)
        ApplySampling();
}

// the pc's ReduceMouseLag (d3ddrv 0x10016e80 and 0x100154c0): with one frame ahead, a frame starts only once the gpu
// has finished the one before it, as the pc waited at Lock for the event it issued at the last Unlock
int GFramesAhead = 2;
bool FramesAheadAvailable() { return true; }
void SetFramesAhead(int frames) { GFramesAhead = frames < 1 ? 1 : frames; }
void ReleaseFreed() {}

int MaxTerrainLayers()
{
    return 3;
}

bool SupportsSamples(int samples)
{
    return std::find(GSampleCounts.begin(), GSampleCounts.end(), samples) != GSampleCounts.end();
}

void SetSamples(int samples)
{
    FGlCall Call("SetSamples");
    GSamplesWanted = samples < 2 ? 1 : samples;
}

void SetAntiAliasing(bool on)
{
    FGlCall Call("SetAntiAliasing");
    if (!GReady)
        return;
    if (on)
        glEnable(GL_MULTISAMPLE);
    else
        glDisable(GL_MULTISAMPLE);
}

void BackBufferSize(int& width, int& height)
{
    width = GReady ? GBack.Width : 0;
    height = GReady ? GBack.Height : 0;
}

bool ReadBackBuffer(void* pixels, int width, int height)
{
    FGlCall Call("ReadBackBuffer");
    if (!GReady || !pixels || width != GBack.Width || height != GBack.Height)
        return false;
    ResolveBack();
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glGetTextureImage(GBack.Color.Name, 0, GL_BGRA, GL_UNSIGNED_BYTE, width * height * 4, pixels);
    return true;
}

void CopyBackBuffer(void* target)
{
    FGlCall Call("CopyBackBuffer");
    FTarget* Target = static_cast<FTarget*>(target);
    if (!GReady || !Target || Target->bCube)
        return;
    ResolveBack();
    const bool bSame = Target->Width == GBack.Width && Target->Height == GBack.Height;
    glBlitNamedFramebuffer(BackImageFramebuffer(), Target->Framebuffer, 0, 0, GBack.Width, GBack.Height, 0, 0, Target->Width, Target->Height,
        GL_COLOR_BUFFER_BIT, bSame ? GL_NEAREST : GL_LINEAR);
}

void BeginFrame()
{
    FGlCall Call("BeginFrame");
    if (!GReady)
        return;
    // a new FSAA level makes the frame again
    if (BackSamples() != GBack.Samples)
        RemakeBack(GBack.Width, GBack.Height);
    // the part of the ring this frame fills was last filled three frames ago
    if (GLsync Fence = GRingFences[GRingPart])
    {
        glClientWaitSync(Fence, GL_SYNC_FLUSH_COMMANDS_BIT, ~GLuint64(0));
        glDeleteSync(Fence);
        GRingFences[GRingPart] = nullptr;
    }
    if (GFramesAhead == 1)
    {
        if (GLsync Last = GRingFences[(GRingPart + RingParts - 1) % RingParts])
            glClientWaitSync(Last, GL_SYNC_FLUSH_COMMANDS_BIT, ~GLuint64(0));
    }
    GRingHead = 0;
    GLastWorkOffset = -1;
    BindTarget(nullptr);
    SetViewport(0, 0, GBack.Width, GBack.Height);
}

void SetViewport(int x, int y, int width, int height)
{
    GViewportX = x;
    GViewportY = y;
    GViewportW = width;
    GViewportH = height;
}

// a d3d clear stays inside the viewport, as a scissored gl clear does
void Clear(bool color, float r, float g, float b, float a, bool depth, float z, bool stencil, unsigned stencilValue)
{
    FGlCall Call("Clear");
    if (!GReady || (!color && !depth && !stencil))
        return;
    glEnable(GL_SCISSOR_TEST);
    glScissor(GViewportX, GViewportY, GViewportW, GViewportH);
    GLbitfield Bits = 0;
    if (color)
    {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(r, g, b, a);
        Bits |= GL_COLOR_BUFFER_BIT;
    }
    if (depth)
    {
        glDepthMask(GL_TRUE);
        glClearDepthf(z);
        Bits |= GL_DEPTH_BUFFER_BIT;
    }
    if (stencil)
    {
        glStencilMask(0xff);
        glClearStencil(static_cast<GLint>(stencilValue & 0xff));
        Bits |= GL_STENCIL_BUFFER_BIT;
    }
    glClear(Bits);
    glDisable(GL_SCISSOR_TEST);
    MarkDrawn();
}

void EndFrame(bool show)
{
    FGlCall Call("EndFrame");
    if (!GReady)
        return;
    ResolveBack();
    if (show)
    {
        DumpFrame();
        if (!NoPresent())
            Present();
    }
    GRingFences[GRingPart] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    GRingPart = (GRingPart + 1) % RingParts;
    GFrameNumber++;
    glFlush();
}

void* CreateTexture(Format format, int width, int height, int mips)
{
    FGlCall Call("CreateTexture");
    if (!GReady)
        return nullptr;
    FTexture* Texture = new FTexture;
    Texture->Format = InternalFormat(format);
    Texture->Width = width;
    Texture->Height = height;
    glCreateTextures(GL_TEXTURE_2D, 1, &Texture->Name);
    glTextureStorage2D(Texture->Name, std::max(mips, 1), Texture->Format, width, height);
    return Texture;
}

void UploadTexture(void* texture, int mip, int width, int height, const void* data, int bytesPerRow)
{
    FGlCall Call("UploadTexture");
    Upload(static_cast<FTexture*>(texture), mip, -1, width, height, data, bytesPerRow);
}

void* CreateCubeTexture(Format format, int size, int mips)
{
    FGlCall Call("CreateCubeTexture");
    if (!GReady)
        return nullptr;
    FTexture* Texture = new FTexture;
    Texture->Target = GL_TEXTURE_CUBE_MAP;
    Texture->Format = InternalFormat(format);
    Texture->Width = Texture->Height = size;
    glCreateTextures(GL_TEXTURE_CUBE_MAP, 1, &Texture->Name);
    glTextureStorage2D(Texture->Name, std::max(mips, 1), Texture->Format, size, size);
    return Texture;
}

void UploadCubeFace(void* texture, int face, int mip, int size, const void* data, int bytesPerRow)
{
    FGlCall Call("UploadCubeFace");
    Upload(static_cast<FTexture*>(texture), mip, face, size, size, data, bytesPerRow);
}

void DestroyTexture(void* texture)
{
    FGlCall Call("DestroyTexture");
    FTexture* Texture = static_cast<FTexture*>(texture);
    if (!Texture)
        return;
    glDeleteTextures(1, &Texture->Name);
    delete Texture;
}

void* CreateBuffer(const void* data, int bytes)
{
    FGlCall Call("CreateBuffer");
    if (!GReady || bytes <= 0)
        return nullptr;
    FBuffer* Buffer = new FBuffer;
    glCreateBuffers(1, &Buffer->Name);
    glNamedBufferStorage(Buffer->Name, bytes, data, 0);
    Buffer->Bytes = bytes;
    return Buffer;
}

void DestroyBuffer(void* buffer)
{
    FGlCall Call("DestroyBuffer");
    FBuffer* Buffer = static_cast<FBuffer*>(buffer);
    if (!Buffer)
        return;
    glDeleteBuffers(1, &Buffer->Name);
    delete Buffer;
}

void* CreateRenderTarget(int width, int height)
{
    FGlCall Call("CreateRenderTarget");
    if (!GReady)
        return nullptr;
    FTarget* Target = new FTarget;
    MakeTargetTextures(*Target, width, height);
    GTargets.insert(Target);
    return Target;
}

void* CreateCubeRenderTarget(int size)
{
    FGlCall Call("CreateCubeRenderTarget");
    if (!GReady || size <= 0)
        return nullptr;
    FTarget* Target = new FTarget;
    Target->bCube = true;
    MakeTargetTextures(*Target, size, size);
    GTargets.insert(Target);
    return Target;
}

void SetCubeRenderTargetFace(void* target, int face)
{
    FGlCall Call("SetCubeRenderTargetFace");
    FTarget* Target = static_cast<FTarget*>(target);
    if (!GReady || !Target || !Target->bCube)
        return;
    glNamedFramebufferTextureLayer(Target->Framebuffer, GL_COLOR_ATTACHMENT0, Target->Color.Name, 0, std::clamp(face, 0, 5));
    const GLenum Status = glCheckNamedFramebufferStatus(Target->Framebuffer, GL_FRAMEBUFFER);
    if (Status != GL_FRAMEBUFFER_COMPLETE)
        SDL_Log("opengl: cube render target %d face %d incomplete (0x%x)", Target->Width, face, Status);
    BindTarget(Target);
    SetViewport(0, 0, Target->Width, Target->Height);
}

void ResizeRenderTarget(void* target, int width, int height)
{
    FGlCall Call("ResizeRenderTarget");
    FTarget* Target = static_cast<FTarget*>(target);
    if (!Target)
        return;
    FreeTargetTextures(*Target);
    MakeTargetTextures(*Target, width, height);
    // the next SetRenderTarget binds it again
    if (Target == GCurrentTarget)
        BindTarget(nullptr);
}

void DestroyRenderTarget(void* target)
{
    FGlCall Call("DestroyRenderTarget");
    FTarget* Target = static_cast<FTarget*>(target);
    if (!Target)
        return;
    if (Target == GCurrentTarget)
        BindTarget(nullptr);
    GTargets.erase(Target);
    FreeTargetTextures(*Target);
    glDeleteFramebuffers(1, &Target->Framebuffer);
    delete Target;
}

void SetRenderTarget(void* target)
{
    FGlCall Call("SetRenderTarget");
    if (!GReady)
        return;
    FTarget* Target = static_cast<FTarget*>(target);
    BindTarget(Target);
    SetViewport(0, 0, Target ? Target->Width : GBack.Width, Target ? Target->Height : GBack.Height);
}

void* RenderTargetColor(void* target)
{
    return target ? &static_cast<FTarget*>(target)->Color : nullptr;
}

// AIWHA_GL_DEBUG: a draw that reads a vertex past the end of its data, which gl leaves undefined (a driver may read
// other memory, or stop). logged 20 times, then every 1000th time with its count.
bool CheckRanges()
{
    static const bool On = getenv("AIWHA_GL_DEBUG") != nullptr;
    return On;
}

void ReportRange(const char* What, long long Vertex, long long Count)
{
    static unsigned Seen;
    if (++Seen > 20 && Seen % 1000)
        return;
    SDL_Log("opengl check: frame %d, in %s: vertex %lld read from %s with %lld (%u such draws)", GFrameNumber, GGlCall, Vertex, What, Count, Seen);
}

// the first and last vertex an indexed draw reads, from its indices
void IndexRange(const void* Indices, int IndexSize, int Count, long long& Low, long long& High)
{
    Low = 0x7fffffffffffLL;
    High = -1;
    for (int i = 0; i < Count; i++)
    {
        const long long Index = IndexSize == 4 ? static_cast<const uint32_t*>(Indices)[i] : static_cast<const uint16_t*>(Indices)[i];
        Low = std::min(Low, Index);
        High = std::max(High, Index);
    }
}

void CheckDrawRanges(const Geometry& geometry, int Count)
{
    long long Low = geometry.FirstVertex, High = static_cast<long long>(geometry.FirstVertex) + Count - 1;
    if (geometry.IndexData)
    {
        IndexRange(geometry.IndexData, geometry.IndexSize, Count, Low, High);
        Low += geometry.BaseVertex;
        High += geometry.BaseVertex;
    }
    if (High < 0)
        return;
    if (Low < 0)
        ReportRange("a draw's base vertex", Low, 0);
    for (int a = 0; a < AttribCount; a++)
    {
        const AttribSource& From = geometry.Attribs[a];
        if (From.Type == AttribType::None || From.Stream >= geometry.NumStreams)
            continue;
        const Stream& S = geometry.Streams[From.Stream];
        const long long Bytes = S.Buffer ? static_cast<FBuffer*>(S.Buffer)->Bytes : S.Data ? S.Bytes : 0;
        const int Size = From.Type == AttribType::Color ? 4 : From.Type == AttribType::Float2 ? 8 : 12;
        // the vertices whose attribute lies wholly inside the stream
        const long long Vertices = S.Stride > 0 ? (Bytes - From.Offset - Size) / S.Stride + 1 : (Bytes >= From.Offset + Size ? 0x7fffffffffffLL : 0);
        if (High >= Vertices)
            ReportRange(S.Buffer ? "a kept stream" : "a copied stream", High, Vertices);
    }
}

void Draw(const DrawState& state, const Geometry& geometry)
{
    FGlCall Call("Draw");
    const int Count = geometry.IndexData ? geometry.IndexCount : geometry.VertexCount;
    if (!GReady || Count <= 0)
        return;

    // a check of the terrain's layers a pass, AIWHA_TERRAIN_AB=1: odd frames draw each layer of a pass that sums
    // several as a pass of its own, the first as the pass is and the others added and fogged to black, as the passes
    // of one layer each add up. the other layers' textures are left unbound, which sample as black
    static const bool TerrainAB = getenv("AIWHA_TERRAIN_AB") != nullptr;
    if (TerrainAB && (GFrameNumber & 1) && (state.TerrainWeight == 3 || (state.TerrainWeight == 1 && state.TerrainLayers > 0)))
    {
        const int Layers = std::clamp(state.TerrainLayers, 0, 2) + 1;
        void* const Textures[3] = {state.Texture, state.TerrainTexture[0], state.TerrainTexture[1]};
        for (int l = 0; l < Layers; l++)
        {
            DrawState One = state;
            One.TerrainLayers = 2;
            One.Texture = l == 0 ? Textures[0] : nullptr;
            One.TerrainTexture[0] = l == 1 ? Textures[1] : nullptr;
            One.TerrainTexture[1] = l == 2 ? Textures[2] : nullptr;
            if (state.TerrainWeight == 1 && state.TerrainLayers < 2)
                One.TerrainMask[1] = nullptr;
            if (l > 0)
            {
                One.BlendMode = Blend::Add;
                One.DepthWrite = false;
                One.FogColor[0] = One.FogColor[1] = One.FogColor[2] = 0.f;
            }
            const int Saved = GFrameNumber;
            GFrameNumber = 0;
            Draw(One, geometry);
            GFrameNumber = Saved;
        }
        return;
    }

    ApplyDepthState(state);
    ApplyBlend(state.BlendMode);
    MarkDrawn();
    glBindVertexArray(GFixedVao);

    VertexUniforms VU = {};
    memcpy(VU.Matrix, state.Matrix, sizeof(VU.Matrix));
    // xbox pixel centres sit on whole coordinates and gl's on halves: move everything half a pixel right and down
    for (int Col = 0; Col < 4; Col++)
    {
        VU.Matrix[Col * 4 + 0] += VU.Matrix[Col * 4 + 3] / static_cast<float>(GViewportW);
        VU.Matrix[Col * 4 + 1] -= VU.Matrix[Col * 4 + 3] / static_cast<float>(GViewportH);
    }
    memcpy(VU.Tint, state.Tint, sizeof(VU.Tint));
    const float* Sets[] = {state.UV, state.UV2, state.MaskUV, state.EmissiveUV, state.EmissiveMaskUV, state.EmissiveUV2, state.DetailUV,
        state.OpacityUV, state.BumpUV, state.SpecMaskUV, state.OuterUV};
    for (int i = 0; i < 11; i++)
        SplitUV(Sets[i], VU.UV[i * 2], VU.UV[i * 2 + 1]);

    // the inputs, each from its stream; d3d's bgra colour bytes are a format gl reads as it is
    int Inputs = 0;
    for (int a = 0; a < AttribCount; a++)
    {
        const AttribSource& From = geometry.Attribs[a];
        if (From.Type == AttribType::None || From.Stream >= geometry.NumStreams)
        {
            glDisableVertexArrayAttrib(GFixedVao, a);
            continue;
        }
        Inputs |= 1 << a;
        glEnableVertexArrayAttrib(GFixedVao, a);
        if (From.Type == AttribType::Color)
            glVertexArrayAttribFormat(GFixedVao, a, GL_BGRA, GL_UNSIGNED_BYTE, GL_TRUE, From.Offset);
        else
            glVertexArrayAttribFormat(GFixedVao, a, From.Type == AttribType::Float2 ? 2 : 3, GL_FLOAT, GL_FALSE, From.Offset);
        glVertexArrayAttribBinding(GFixedVao, a, From.Stream);
    }
    VU.Flags[0] = Inputs;
    for (int i = 0; i < geometry.NumStreams && i < MaxStreams; i++)
    {
        const Stream& From = geometry.Streams[i];
        GLuint Name = GRing;
        GLintptr Offset = 0;
        if (From.Buffer)
            Name = static_cast<FBuffer*>(From.Buffer)->Name;
        else if (From.Data && From.Bytes > 0)
            Offset = RingCopy(From.Data, From.Bytes, 16);
        if (Offset < 0)
            return;
        glVertexArrayVertexBuffer(GFixedVao, i, Name, Offset, From.Stride);
    }
    if (CheckRanges())
        CheckDrawRanges(geometry, Count);
    // the indices are copied before the uniforms: a copy that fills the ring's part starts it again from its
    // beginning, which may hold the vertex work an earlier draw left that this draw would otherwise reuse
    GLintptr RingIndexOffset = 0;
    if (geometry.IndexData && !geometry.IndexBuffer)
    {
        RingIndexOffset = RingCopy(geometry.IndexData, static_cast<GLsizeiptr>(Count) * geometry.IndexSize, 4);
        if (RingIndexOffset < 0)
            return;
    }

    FragmentUniforms FU = {
        {
            {state.Texture || state.BaseCube, state.Lightmap != nullptr, state.Modulate2X, state.CombineOp},
            {state.AlphaOp, state.InvertMask, state.MaskTexture != nullptr, state.Fog},
            {state.SelfIllumination, state.EmissiveOp, state.Emissive != nullptr, state.Emissive2 != nullptr},
            {state.ProjectorFB, state.ProjectorBase, state.Gradient != nullptr, state.Texture2 != nullptr},
            {state.CombineLight, state.TerrainWeight, state.Detail != nullptr, state.OpacityMode},
            {state.CombineSwap, state.MaskSource, state.ParticleMode, state.DiffuseEnv != nullptr},
            {state.DiffuseEnvCube, state.DiffuseEnvOp, state.Bump != nullptr, state.BumpLuma},
            {state.SpecEnv != nullptr, state.SpecEnvCube, state.SpecOp, state.SpecMask != nullptr},
            {state.SpecMaskFromBase, state.SpecMaskInvert, state.Outer != nullptr,
                state.TerrainWeight == 1 || state.TerrainWeight == 3 ? std::clamp(state.TerrainLayers, 0, 2) : 0},
            {state.Modifier, state.BaseCube != nullptr, state.ProjectorFades},
        },
        {state.AlphaRef, state.CombineScale, state.FogStart, state.FogEnd},
        {state.FogColor[0], state.FogColor[1], state.FogColor[2], 1.f},
        {state.MaskConstant, state.BumpScale, state.LumaScale, state.LumaOffset},
        {state.SpecBumpScale, state.SpecLumaScale, state.SpecLumaOffset, state.OpacityConstant},
        {}, {}, {}, {},
        {state.ModifierColor[0], state.ModifierColor[1], state.ModifierColor[2], state.ModifierColor[3]},
    };
    memcpy(FU.Color1, state.Color1, sizeof(FU.Color1));
    memcpy(FU.Color2, state.Color2, sizeof(FU.Color2));
    memcpy(FU.Emissive1, state.EmissiveColor, sizeof(FU.Emissive1));
    memcpy(FU.Emissive2, state.EmissiveColor2, sizeof(FU.Emissive2));

    glUseProgram(FixedProgramFor(FU));

    // the fixed function vertex work
    const VertexWork& W = state.Work;
    WorkUniforms WU = {};
    memcpy(WU.L2W, W.LocalToWorld, sizeof(WU.L2W));
    memcpy(WU.L2C, W.LocalToCamera, sizeof(WU.L2C));
    memcpy(WU.C2W, W.CameraToWorld, sizeof(WU.C2W));
    memcpy(WU.Eye, W.Eye, 12);
    memcpy(WU.GlobalColor, W.GlobalColor, 16);
    memcpy(WU.Ambient, W.Ambient, 12);
    WU.Flags0[0] = W.ColorSource;
    WU.Flags0[1] = W.Lit;
    WU.Flags0[2] = W.Lit && W.StaticAdd;
    WU.Flags0[3] = W.Lit ? std::clamp(W.NumLights, 0, MaxLights) : 0;
    WU.Flags1[0] = W.Terrain;
    WU.Flags1[1] = state.ProjectorFB >= 0 ? W.Projector : 0;
    WU.Flags1[2] = W.Projector == 2 && W.ProjectorAtten;
    WU.Flags2[0] = W.DiffuseGen.On;
    WU.Flags2[1] = W.SpecGen.On;
    WU.Flags2[2] = W.CoordsGen.On;
    WU.Flags2[3] = W.UVSplit;
    memcpy(WU.Terrain, W.TerrainU, 16);
    memcpy(WU.Terrain + 4, W.TerrainV, 16);
    for (int l = 0; l < 2; l++)
    {
        memcpy(WU.Terrain + 8 + l * 8, W.TerrainU2[l], 16);
        memcpy(WU.Terrain + 12 + l * 8, W.TerrainV2[l], 16);
    }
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

    const GLintptr VUOffset = RingCopy(&VU, sizeof(VU), GUniformAlign);
    const GLintptr FUOffset = RingCopy(&FU, sizeof(FU), GUniformAlign);
    if (GLastWorkOffset < 0 || memcmp(&WU, &GLastWork, sizeof(WU)) != 0)
    {
        GLastWork = WU;
        GLastWorkOffset = RingCopy(&WU, sizeof(WU), GUniformAlign);
    }
    if (VUOffset < 0 || FUOffset < 0 || GLastWorkOffset < 0)
        return;
    glBindBufferRange(GL_UNIFORM_BUFFER, 0, GRing, VUOffset, sizeof(VU));
    glBindBufferRange(GL_UNIFORM_BUFFER, 1, GRing, GLastWorkOffset, sizeof(WU));
    glBindBufferRange(GL_UNIFORM_BUFFER, 2, GRing, FUOffset, sizeof(FU));

    // every unit is bound for every draw, so no unit still holds a texture that is now a render target
    GLuint Textures[UnitCount] = {};
    GLuint Samplers[UnitCount];
    for (GLuint& Sampler : Samplers)
        Sampler = GSamplers[0];
    Textures[UnitBase] = TextureName(state.Texture);
    Samplers[UnitBase] = GSamplers[(state.ClampU ? 1 : 0) | (state.ClampV ? 2 : 0)];
    Textures[UnitLightmap] = TextureName(state.Lightmap);
    Samplers[UnitLightmap] = GSamplers[3];
    Textures[UnitSecond] = TextureName(state.Texture2);
    Textures[UnitMask] = TextureName(state.MaskTexture);
    Samplers[UnitMask] = GSamplers[state.TerrainWeight ? 3 : 0];
    Textures[UnitEmissive] = TextureName(state.Emissive);
    Textures[UnitEmissiveMask] = TextureName(state.EmissiveMask);
    Textures[UnitEmissive2] = TextureName(state.Emissive2);
    Textures[UnitOuter] = TextureName(state.Outer);
    Textures[UnitGradient] = TextureName(state.Gradient);
    Samplers[UnitGradient] = GSamplers[3];
    Textures[UnitDetail] = TextureName(state.Detail);
    Samplers[UnitDetail] = GSamplers[SamplerDetail];
    Textures[UnitOpacity] = TextureName(state.Opacity);
    Textures[state.DiffuseEnvCube ? UnitDiffuseEnvCube : UnitDiffuseEnv] = TextureName(state.DiffuseEnv);
    if (state.BaseCube)
        Textures[UnitDiffuseEnvCube] = TextureName(state.BaseCube);
    Samplers[UnitDiffuseEnv] = Samplers[UnitDiffuseEnvCube] = GSamplers[3];
    Textures[UnitBump] = TextureName(state.Bump);
    Textures[state.SpecEnvCube ? UnitSpecEnvCube : UnitSpecEnv] = TextureName(state.SpecEnv);
    Samplers[UnitSpecEnv] = Samplers[UnitSpecEnvCube] = GSamplers[3];
    Textures[UnitSpecMask] = TextureName(state.SpecMask);
    for (int l = 0; l < 2; l++)
    {
        Textures[UnitTerrain1 + l] = TextureName(state.TerrainTexture[l]);
        Textures[UnitTerrainMask1 + l] = TextureName(state.TerrainMask[l]);
        Samplers[UnitTerrainMask1 + l] = GSamplers[3];
    }
    glBindTextures(0, UnitCount, Textures);
    glBindSamplers(0, UnitCount, Samplers);

    const GLenum Mode = Primitive(geometry.Primitive);
    if (!geometry.IndexData)
    {
        glDrawArrays(Mode, geometry.FirstVertex, Count);
        return;
    }
    const GLenum IndexType = geometry.IndexSize == 4 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
    GLintptr IndexOffset;
    if (geometry.IndexBuffer)
    {
        glVertexArrayElementBuffer(GFixedVao, static_cast<FBuffer*>(geometry.IndexBuffer)->Name);
        IndexOffset = static_cast<GLintptr>(geometry.FirstIndex) * geometry.IndexSize;
    }
    else
    {
        glVertexArrayElementBuffer(GFixedVao, GRing);
        IndexOffset = RingIndexOffset;
    }
    glDrawElementsBaseVertex(Mode, Count, IndexType, reinterpret_cast<const void*>(IndexOffset), geometry.BaseVertex);
}

void* CreateHwProgram(const char* vertexText, const char* pixelText, const char* macros, unsigned cubeStages, unsigned colorInputs)
{
    FGlCall Call("CreateHwProgram");
    if (!GReady)
        return nullptr;
    std::string Vertex, Fragment;
    unsigned Inputs = 0;
    // the built input rows hold colours in rgba order already, so u_half.w stays 0 and the colour inputs are read as they are
    if (!TranslateHardwareShaderGlsl(vertexText, pixelText, macros ? macros : "", cubeStages, colorInputs, true, Vertex, Fragment, Inputs))
        return nullptr;
    // the translator writes glsl 1.10 words
    const std::string Common = "#version 450 core\n#define texture2D texture\n#define textureCube texture\n";
    auto Replace = [](std::string Text, const std::string& From, const std::string& To) {
        for (size_t At = Text.find(From); At != std::string::npos; At = Text.find(From, At + To.size()))
            Text.replace(At, From.size(), To);
        return Text;
    };
    Vertex = Common + Replace(Replace(Vertex, "attribute ", "in "), "varying ", "out ");
    Fragment = Common + "out vec4 o_color;\n" + Replace(Replace(Fragment, "varying ", "in "), "gl_FragColor", "o_color");
    const GLuint Program = LinkProgram(CompileShader(GL_VERTEX_SHADER, Vertex, "hardware"), CompileShader(GL_FRAGMENT_SHADER, Fragment, "hardware"),
        "hardware", true);
    if (!Program)
    {
        if (getenv("AIWHA_GL_DEBUG"))
            SDL_Log("opengl: the hardware shader was:\n%s\n%s", Vertex.c_str(), Fragment.c_str());
        return nullptr;
    }
    FHwProgram* Hw = new FHwProgram;
    Hw->Program = Program;
    Hw->Inputs = Inputs;
    Hw->C = glGetUniformLocation(Program, "c");
    Hw->Half = glGetUniformLocation(Program, "u_half");
    Hw->Vts = glGetUniformLocation(Program, "u_vts");
    Hw->UC = glGetUniformLocation(Program, "u_c");
    Hw->Ts = glGetUniformLocation(Program, "u_ts");
    Hw->Sg = glGetUniformLocation(Program, "u_sg");
    Hw->Bump = glGetUniformLocation(Program, "u_bump");
    Hw->ARef = glGetUniformLocation(Program, "u_aref");
    for (int Stage = 0; Stage < 4; Stage++)
    {
        const GLint Sampler = glGetUniformLocation(Program, ("s" + std::to_string(Stage)).c_str());
        if (Sampler >= 0)
            glProgramUniform1i(Program, Sampler, Stage);
    }
    // signed textures are real signed formats here, not kept biased
    if (Hw->Sg >= 0)
    {
        const float Zero[16] = {};
        glProgramUniform4fv(Program, Hw->Sg, 4, Zero);
    }
    return Hw;
}

int HwProgramInputCount(void*)
{
    return 0;
}

// hardware shaders draw from built input rows
bool SupportsHwStreams()
{
    return false;
}

void DrawHwStreams(const HwDrawState&, Prim, const Stream*, int, const HwInput*, int, int, int, const uint32_t*, int, void*) {}

void DrawHw(const HwDrawState& state, Prim prim, const float* inputs, int vertexCount, int inputsPerVertex, const uint32_t* indices, int indexCount,
    void* keptInputs, void* keptIndices16)
{
    FGlCall Call("DrawHw");
    const FHwProgram* Hw = static_cast<const FHwProgram*>(state.Program);
    if (!GReady || vertexCount <= 0 || !Hw || inputsPerVertex <= 0)
        return;
    ApplyDepthState(state.Base);
    MarkDrawn();
    if (state.BlendEnable)
    {
        glEnable(GL_BLEND);
        glBlendFunc(HwBlendFactor(state.SrcBlend), HwBlendFactor(state.DestBlend));
    }
    else
        glDisable(GL_BLEND);
    glUseProgram(Hw->Program);
    glBindVertexArray(GHwVao);

    GLuint Rows = GRing;
    GLintptr RowsOffset = 0;
    if (keptInputs)
        Rows = static_cast<FBuffer*>(keptInputs)->Name;
    else
        RowsOffset = RingCopy(inputs, static_cast<GLsizeiptr>(vertexCount) * inputsPerVertex * 16, 16);
    if (RowsOffset < 0)
        return;
    if (CheckRanges())
    {
        const long long Rows16 = static_cast<long long>(inputsPerVertex) * 16;
        const long long Vertices = keptInputs ? static_cast<FBuffer*>(keptInputs)->Bytes / Rows16 : vertexCount;
        long long Low = 0, High = vertexCount - 1;
        if (indices)
            IndexRange(indices, 4, indexCount, Low, High);
        if (High >= Vertices)
            ReportRange(keptInputs ? "kept inputs" : "copied inputs", High, Vertices);
        if (keptIndices16 && indices && High > 0xffff)
            ReportRange("16 bit kept indices", High, 0x10000);
    }
    glVertexArrayVertexBuffer(GHwVao, 0, Rows, RowsOffset, inputsPerVertex * 16);
    for (int i = 0; i < 16; i++)
    {
        if ((Hw->Inputs & (1u << i)) && i < inputsPerVertex)
        {
            glEnableVertexArrayAttrib(GHwVao, i);
            glVertexArrayAttribFormat(GHwVao, i, 4, GL_FLOAT, GL_FALSE, i * 16);
            glVertexArrayAttribBinding(GHwVao, i, 0);
        }
        else
            glDisableVertexArrayAttrib(GHwVao, i);
    }

    if (Hw->C >= 0)
        glProgramUniform4fv(Hw->Program, Hw->C, 96, state.VertexConstants);
    if (Hw->UC >= 0)
        glProgramUniform4fv(Hw->Program, Hw->UC, 8, state.PixelConstants);
    const float Half[4] = {1.f / static_cast<float>(GViewportW), 1.f / static_cast<float>(GViewportH), 1.f, 0.f};
    if (Hw->Half >= 0)
        glProgramUniform4fv(Hw->Program, Hw->Half, 1, Half);
    if (Hw->ARef >= 0)
        glProgramUniform1f(Hw->Program, Hw->ARef, state.Base.AlphaRef);
    if (Hw->Bump >= 0)
        glProgramUniform4fv(Hw->Program, Hw->Bump, 1, state.BumpScale);
    // linear textures (format 13, movie frames) are addressed in texels, as on the xbox; render targets from 0 to 1, as on the pc
    float Scales[16];
    GLuint Textures[4], Samplers[4];
    for (int i = 0; i < 4; i++)
    {
        const FTexture* Texture = static_cast<const FTexture*>(state.Textures[i]);
        // an empty stage reads (0, 0, 0, 1) as on d3d
        if (!Texture)
            Texture = (state.CubeStages & (1u << i)) ? &GEmptyCube : &GEmpty;
        Textures[i] = Texture->Name;
        Samplers[i] = GSamplers[(state.ClampU[i] ? 1 : 0) | (state.ClampV[i] ? 2 : 0)];
        const bool bTexels = state.Linear[i] && Texture->Width > 0 && Texture->Height > 0;
        Scales[i * 4 + 0] = bTexels ? 1.f / static_cast<float>(Texture->Width) : 1.f;
        Scales[i * 4 + 1] = bTexels ? 1.f / static_cast<float>(Texture->Height) : 1.f;
        Scales[i * 4 + 2] = Scales[i * 4 + 3] = 1.f;
    }
    if (Hw->Ts >= 0)
        glProgramUniform4fv(Hw->Program, Hw->Ts, 4, Scales);
    if (Hw->Vts >= 0)
        glProgramUniform4fv(Hw->Program, Hw->Vts, 4, Scales);
    glBindTextures(0, 4, Textures);
    glBindSamplers(0, 4, Samplers);

    const GLenum Mode = Primitive(prim);
    if (!indices)
    {
        glDrawArrays(Mode, 0, vertexCount);
        return;
    }
    if (keptIndices16)
    {
        glVertexArrayElementBuffer(GHwVao, static_cast<FBuffer*>(keptIndices16)->Name);
        glDrawElements(Mode, indexCount, GL_UNSIGNED_SHORT, nullptr);
        return;
    }
    const GLintptr IndexOffset = RingCopy(indices, static_cast<GLsizeiptr>(indexCount) * 4, 4);
    if (IndexOffset < 0)
        return;
    glVertexArrayElementBuffer(GHwVao, GRing);
    glDrawElements(Mode, indexCount, GL_UNSIGNED_INT, reinterpret_cast<const void*>(IndexOffset));
}

void BeginQuery(int slot)
{
    FGlCall Call("BeginQuery");
    if (!GReady || slot < 0 || slot >= MaxQueries)
        return;
    glBeginQuery(GL_SAMPLES_PASSED, GQueries[slot]);
    GQueryUsed[slot] = true;
}

void EndQuery()
{
    FGlCall Call("EndQuery");
    if (GReady)
        glEndQuery(GL_SAMPLES_PASSED);
}

bool QueryResult(int slot, unsigned& samples)
{
    FGlCall Call("QueryResult");
    if (!GReady || slot < 0 || slot >= MaxQueries || !GQueryUsed[slot])
        return false;
    GLuint Available = 0;
    glGetQueryObjectuiv(GQueries[slot], GL_QUERY_RESULT_AVAILABLE, &Available);
    if (!Available)
        return false;
    GLuint Result = 0;
    glGetQueryObjectuiv(GQueries[slot], GL_QUERY_RESULT, &Result);
    samples = Result;
    return true;
}

// the opengl backend draws on the game thread: no frame memory, and jobs run at once
void* FrameAlloc(int) { return nullptr; }
void RunJob(void (*fn)(void*), void* arg) { fn(arg); }
void WaitJobs() {}

}
