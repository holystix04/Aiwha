// the vita graphics backend, on vitaGL. a draw's state picks one of many small shader programs, each built the first
// time it is needed with only the features that draw uses, since the gpu pays for every branch and sampler.
#include <atomic>
#include <cmath>
#include <cctype>
#include <algorithm>
#include <cstdint>
#include <malloc.h>
#include <mutex>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>
#include <vitaGL.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/display.h>
#include <psp2/gxm.h>
#include "PortGfx.h"
#include "VitaGfxImpl.h"
#include "HardwareShaderGlsl.h"
#include "ShaderPack.h"
#include "VitaLog.h"
#include "PortProfile.h"

// the newlib heap size VitaApp.cpp sets
extern unsigned int _newlib_heap_size_user;

using namespace port::gfx;

// vitaGL's count of objects freed at the present after next but three (utils/mem_utils.h)
extern "C" int frame_elem_purge_idx;

namespace {

int GTargetCount = 0;               // render targets alive
// every 10 s one frame is timed: the gpu is waited on at each scene's end, and the log shows each scene's target,
// clears, draws, the render thread's time recording it and the gpu's time left after that
bool GTracing = false;
unsigned long long GNextTrace = 0, GSceneStart = 0, GTraceCpu = 0, GTraceGpu = 0;
int GSceneDraws = 0;
// in a timed frame, what a scene of few draws (the frame effect passes) draws, so their gpu time can be told apart
std::string GSceneWhat;
// ux0:data/deltasquad/tracedraws: the timed frame also waits on every draw to a target and logs each scene's slowest
// draws (each wait splits the scene, so the times carry a scene's store and load; the order is what counts)
bool GTraceDraws = false;
std::string GLastDrawWhat;
std::vector<std::pair<float, std::string>> GDrawTimes;
std::string GTraceLine;
// in the timed frame each screen draw is waited on too, to show which of them the screen's time goes to
unsigned long long GDrawMark = 0;
struct FTimedScreenDraw
{
    const char* Kind;
    int Count;
    ~FTimedScreenDraw();
};
// a hardware program's pixel work for the trace: instructions and texture reads
void TraceHwDraw(const std::string& PixelText, int Vertices, int Blend)
{
    if (GSceneDraws > 3 && !GTraceDraws)
        return;
    int Instructions = 0, Reads = 0;
    size_t At = 0;
    while (At < PixelText.size())
    {
        size_t End = PixelText.find('\n', At);
        if (End == std::string::npos)
            End = PixelText.size();
        size_t First = PixelText.find_first_not_of(" \t\r", At);
        if (First != std::string::npos && First < End && PixelText[First] != ';' && PixelText.compare(First, 2, "//") != 0 &&
            PixelText.compare(First, 3, "ps.") != 0 && PixelText.compare(First, 3, "def") != 0)
        {
            Instructions++;
            if (PixelText.compare(First, 3, "tex") == 0)
                Reads++;
        }
        At = End + 1;
    }
    char Part[64];
    snprintf(Part, sizeof(Part), "hw %d tex %d ops %dv b%d", Reads, Instructions, Vertices, Blend);
    GLastDrawWhat = Part;
    if (GSceneDraws <= 3)
        GSceneWhat += (GSceneWhat.empty() ? "" : "; ") + GLastDrawWhat;
}

// ends the timed scene: waits for the gpu and adds the scene's numbers to the line
void EndTimedScene()
{
    const unsigned long long Recorded = sceKernelGetProcessTimeWide();
    glFinish();
    const unsigned long long Done = sceKernelGetProcessTimeWide();
    GTraceCpu += Recorded - GSceneStart;
    GTraceGpu += Done - Recorded;
    char Part[64];
    snprintf(Part, sizeof(Part), " %dd %.1f/%.1f", GSceneDraws, (Recorded - GSceneStart) / 1000.0, (Done - Recorded) / 1000.0);
    GTraceLine += Part;
    if (!GSceneWhat.empty() && GSceneDraws <= 3)
        GTraceLine += " {" + GSceneWhat + "}";
    GSceneWhat.clear();
    if (!GDrawTimes.empty())
    {
        std::sort(GDrawTimes.begin(), GDrawTimes.end(), [](const auto& A, const auto& B) { return A.first > B.first; });
        GTraceLine += " slowest";
        for (size_t i = 0; i < GDrawTimes.size() && i < 8; i++)
        {
            char Time[32];
            snprintf(Time, sizeof(Time), " <%.2f ", GDrawTimes[i].first);
            GTraceLine += Time + GDrawTimes[i].second + ">";
        }
        GDrawTimes.clear();
    }
    GSceneDraws = 0;
    GSceneStart = sceKernelGetProcessTimeWide();
    GDrawMark = GSceneStart;
}
// screen clears made before anything is drawn to the screen are held and made at its next draw, so a screen that is
// only cleared before the frame moves to a target costs no gpu scene (a full colour and depth store and load)
struct FPendingClear
{
    GLbitfield Bits;
    float R, G, B, A, Z;
    unsigned Stencil;
    int X, Y, W, H;
};
std::vector<FPendingClear> GScreenClears;
bool GScreenDrawn = false;
// every draw on any target bumps this; a clear repeating the last one with nothing drawn since is skipped (each
// clear is a full screen quad in vitaGL)
unsigned GDrawSerial = 0;
// port: vertex bytes handed to vitaGL per draw and program binds, for the 10 s memory line (render thread)
unsigned long long GPortVertexBytes = 0;
unsigned GPortProgramBinds = 0, GPortDrawsCounted = 0;

constexpr int ScreenWidth = 960;
constexpr int ScreenHeight = 544;

// the varyings a program passes, each only when its fragment program reads it
const char* const GVaryings = R"(
varying vec4 v_color;
#ifdef V_UV
varying vec2 v_uv;
#endif
#ifdef V_UV2
varying vec2 v_uv2;
#endif
#ifdef V_UVB
varying vec2 v_uvB;
#endif
#ifdef V_UVM
varying vec2 v_uvM;
#endif
#ifdef V_UVE
varying vec2 v_uvE;
#endif
#ifdef V_UVEM
varying vec2 v_uvEM;
#endif
#ifdef V_UVCM
varying vec2 v_uvCM;
#endif
#ifdef V_REFL
varying vec3 v_refl;
#endif
#ifdef V_FOG
varying float v_fog;
#endif
#ifdef V_PROJ
varying vec3 v_proj;
varying float v_atten;
#endif
#ifdef V_GRAD
varying vec2 v_grad;
#endif
#ifdef V_UVD
varying vec2 v_uvD;
#endif
#ifdef V_UVO
varying vec2 v_uvO;
#endif
#ifdef V_ENV
varying vec3 v_env;
#endif
#ifdef V_UVBUMP
varying vec2 v_uvBump;
#endif
#ifdef V_SENV
varying vec3 v_senv;
#endif
#ifdef V_UVSM
varying vec2 v_uvSM;
#endif
)";

const char* const GVertexSource = R"(
#ifdef A_POS
attribute vec3 a_pos;
#endif
#ifdef A_NORMAL
attribute vec3 a_normal;
#endif
#ifdef A_DIFFUSE
attribute vec4 a_diffuse;
#endif
#ifdef A_SPECULAR
attribute vec4 a_specular;
#endif
#ifdef A_UV
attribute vec2 a_uv;
#endif
#ifdef A_UV2
attribute vec2 a_uv2;
#endif
#ifdef A_PROJ
attribute vec3 a_proj;
#endif
uniform mat4 u_m; uniform vec4 u_tint; uniform vec4 u_rows[20]; uniform vec4 u_flip;
// vitaGL looks every declared matrix up after compiling and fails on one the compiler stripped, so each is declared
// only where it is read
#ifdef WORLD
uniform mat4 u_l2w;
#endif
#ifdef CAMERA
uniform mat4 u_l2c; uniform mat4 u_c2w;
#endif
uniform vec4 u_eye; uniform vec4 u_gcolor; uniform vec4 u_amb;
#if N_LIGHTS > 0
uniform vec4 u_lights[N_LIGHTS * 5];
#endif
uniform vec4 u_terrain[2]; uniform vec4 u_proj[6]; uniform vec4 u_gen[16]; uniform vec4 u_envuv[2];
vec2 rows(vec3 t, int i) { return vec2(dot(t, u_rows[i].xyz), dot(t, u_rows[i + 1].xyz)); }
// no select on the vertex's own values: a vertex program that branches per vertex runs one vertex at a time on the sgx
vec3 safeNormal(vec3 v) { return v * inversesqrt(max(dot(v, v), 1e-16)); }
#ifdef CAMERA
// a generated env vector: flags (normal, world, sphere), then the matrix's columns
vec3 gen(vec4 f, vec4 c0, vec4 c1, vec4 c2, vec3 n, vec3 r)
{
    vec3 v = mix(r, n, f.x);
    v = mix(v, (u_c2w * vec4(v, 0.0)).xyz, f.y);
    v = vec3(dot(v, c0.xyz), dot(v, c1.xyz), dot(v, c2.xyz));
    return mix(v, vec3(0.5 * v.x + 0.5, 0.5 - 0.5 * v.y, 0.0), f.z);
}
#endif
void main()
{
#ifdef A_POS
    vec4 local = vec4(a_pos, 1.0);
#else
    vec4 local = vec4(0.0, 0.0, 0.0, 1.0);
#endif
#ifdef A_NORMAL
    vec4 normal = vec4(a_normal, 0.0);
#else
    vec4 normal = vec4(0.0, 0.0, 1.0, 0.0);
#endif
    vec4 p = u_m * local;
    // a z bias (u_flip.y steps) takes the depth of the point pulled toward the camera along its view ray by
    // 0.5 + 0.001 w world units a step; x, y and w stay. d3d depth is about w - near, so the nearer point's depth is
    // w - (w - z) w / (w - pull)
    float pull = min(u_flip.y * (0.5 + 0.001 * p.w), 0.5 * p.w);
    float pulled = p.w - (p.w - p.z) * p.w / (p.w - pull);
    float depth = u_flip.y > 0.0 && p.w > 1.0 ? pulled : p.z;
    // d3d depth runs from 0 to w, gl's from -w to w. a render target is drawn upside down so its rows read top first.
    gl_Position = vec4(p.x, p.y * u_flip.x, 2.0 * depth - p.w, p.w);

#if COLOR_SOURCE == 1
    vec4 c = a_diffuse.bgra;
#elif COLOR_SOURCE == 2
    vec4 c = vec4(a_specular.bgr, 1.0);
#elif COLOR_SOURCE == 3
    vec4 c = u_gcolor;
#else
    vec4 c = vec4(1.0);
#endif
#ifdef LIT
    vec3 wpos = (u_l2w * local).xyz;
    vec3 wn = safeNormal((u_l2w * normal).xyz);
    vec3 sum = u_amb.rgb;
#ifdef STATIC_ADD
    sum += c.rgb;
#endif
#if N_LIGHTS > 0
    for (int i = 0; i < N_LIGHTS; i++)
    {
        vec4 lp = u_lights[i * 5];
        vec4 ld = u_lights[i * 5 + 1];
        vec4 ls = u_lights[i * 5 + 2];
        vec4 lc = u_lights[i * 5 + 3];
        vec4 la = u_lights[i * 5 + 4];
        // the light's kind (lp.w) is the same for every vertex, so only those tests branch; the per vertex range and
        // spot tests are arithmetic, which keeps the program running four vertices at a time
        float a = 0.0;
        if (lp.w == 2.0)
            a = max(0.0, -dot(ld.xyz, wn)) * 1.75;
        else if (lp.w != 0.0)
        {
            vec3 l = lp.xyz - wpos;
            float d2 = dot(l, l);
            float inv = inversesqrt(max(d2, 1e-12));
            float d = d2 * inv;
            float inRange = (1.0 - step(ld.w, d)) * step(1e-12, d2);
            a = max(0.0, dot(l, wn) * inv) / max(la.x + la.y * d + la.z * d * d, 1e-6) * inRange;
            // the d3d spot factor, with falloff 1
            if (lp.w == 4.0)
                a *= clamp((-dot(l, ls.xyz) * inv - lc.w) / max(ls.w - lc.w, 1e-6), 0.0, 1.0);
        }
        sum += lc.rgb * a;
    }
#endif
    c.rgb = min(sum, vec3(1.0));
#endif
    v_color = c * u_tint;

#ifdef A_UV
    vec2 uv = a_uv;
#else
    vec2 uv = vec2(0.0);
#endif
#ifdef A_UV2
    vec2 uv2 = a_uv2;
#else
    vec2 uv2 = vec2(0.0);
#endif
#ifdef TERRAIN
    uv2 = uv;
    uv = vec2(dot(local, u_terrain[0]), dot(local, u_terrain[1]));
#endif
    vec3 proj = vec3(0.0);
    vec2 grad = vec2(0.0);
    float atten = 1.0;
#if PROJ_MODE == 1
    proj = a_proj;
    uv = uv2;
#elif PROJ_MODE == 2
    proj = vec3(dot(local, u_proj[0]), dot(local, u_proj[1]), dot(local, u_proj[2]));
    grad = vec2(dot(local, u_proj[3]), dot(local, u_proj[4]));
#ifdef PROJ_ATTEN
    atten = max(0.0, -dot(safeNormal((u_l2w * normal).xyz), u_proj[5].xyz));
#endif
#endif
#ifdef CAMERA
    vec3 cpos = (u_l2c * local).xyz;
    vec3 cn = safeNormal((u_l2c * normal).xyz);
    vec3 inc = safeNormal(cpos);
    vec3 crefl = inc - cn * (2.0 * dot(inc, cn));
#else
    vec3 cn = vec3(0.0);
    vec3 crefl = vec3(0.0);
#endif
    vec3 refl = vec3(0.0);
#ifdef CUBE_REFLECT
#ifdef CUBE_GEN
    refl = gen(u_gen[0], u_gen[1], u_gen[2], u_gen[3], cn, crefl);
#else
    vec3 tv = safeNormal((u_l2w * local).xyz - u_eye.xyz);
    vec3 wn2 = safeNormal((u_l2w * normal).xyz);
    refl = tv - wn2 * (2.0 * dot(tv, wn2));
#endif
#endif
#ifdef DIFFUSE_GEN
    vec3 env = gen(u_gen[4], u_gen[5], u_gen[6], u_gen[7], cn, crefl);
#else
    vec3 env = vec3(0.5, 0.5, 0.0);
#endif
#ifdef SPEC_GEN
    vec3 senv = gen(u_gen[8], u_gen[9], u_gen[10], u_gen[11], cn, crefl);
#else
    vec3 senv = vec3(0.5, 0.5, 0.0);
#endif
#ifdef COORDS_GEN
    vec2 st = gen(u_gen[12], u_gen[13], u_gen[14], u_gen[15], cn, crefl).xy;
#ifdef COORDS_TO_REFL
    refl = vec3(u_envuv[0].x * st.x + u_envuv[0].z * st.y + u_envuv[1].x, u_envuv[0].y * st.x + u_envuv[0].w * st.y + u_envuv[1].y, 0.0);
#else
    uv = st;
#endif
#endif

    vec3 t = vec3(uv, 1.0);
#ifdef V_UV
#ifdef BASE_FROM_UV2
    v_uv = rows(vec3(uv2, 1.0), 0);
#else
    v_uv = rows(t, 0);
#endif
#endif
#ifdef V_UVB
#ifdef SECOND_FROM_UV2
    v_uvB = rows(vec3(uv2, 1.0), 2);
#else
    v_uvB = rows(t, 2);
#endif
#endif
#ifdef V_UVM
    v_uvM = rows(t, 4);
#endif
#ifdef V_UVE
    v_uvE = rows(t, 6);
#endif
#ifdef V_UVEM
    v_uvEM = rows(t, 8);
#endif
#ifdef V_UVCM
    v_uvCM = rows(t, 10);
#endif
#ifdef V_UVD
    v_uvD = rows(t, 12);
#endif
#ifdef V_UVO
    v_uvO = rows(t, 14);
#endif
#ifdef V_UVBUMP
    v_uvBump = rows(t, 16);
#endif
#ifdef V_UVSM
    v_uvSM = rows(t, 18);
#endif
#ifdef V_UV2
    v_uv2 = uv2;
#endif
#ifdef V_REFL
    v_refl = refl;
#endif
#ifdef V_ENV
    v_env = env;
#endif
#ifdef V_SENV
    v_senv = senv;
#endif
#ifdef V_FOG
    // the fog factor is linear in depth, so the vertices' values interpolate to each pixel's; u_flip.zw is the fog range
    v_fog = clamp((u_flip.w - p.w) / max(u_flip.w - u_flip.z, 0.001), 0.0, 1.0);
#endif
#ifdef V_PROJ
    // modifiers apply before the per pixel divide, so they scale the homogeneous coordinate
    v_proj = vec3(dot(proj, u_rows[0].xyz), dot(proj, u_rows[1].xyz), proj.z);
    v_atten = atten;
#endif
#ifdef V_GRAD
    v_grad = grad;
#endif
}
)";

const char* const GFragmentSource = R"(
uniform sampler2D t0; uniform sampler2D t1; uniform sampler2D t2; uniform sampler2D t3; uniform sampler2D t4;
uniform sampler2D t5; uniform samplerCube t6; uniform sampler2D t7; uniform sampler2D t8; uniform sampler2D t9;
uniform sampler2D t10; uniform sampler2D t11; uniform sampler2D t12; uniform samplerCube t12c; uniform sampler2D t13;
uniform sampler2D t14; uniform samplerCube t14c; uniform sampler2D t15;
// alphaRef combineScale fogStart fogEnd | fogColor maskConstant | bumpScale lumaScale lumaOffset sBumpScale |
// sLumaScale sLumaOffset | emissiveColor
uniform vec4 u_fp[5];
vec3 fogged(vec3 c)
{
#ifdef FOG
    return mix(u_fp[1].rgb, c, v_fog);
#else
    return c;
#endif
}
vec4 bump()
{
#ifdef BUMP
    vec4 b = texture2D(t13, v_uvBump);
    // signed bump maps are kept biased by half
    return vec4(b.rg * 2.0 - 1.0, b.b, b.a);
#else
    return vec4(0.0, 0.0, 0.0, 1.0);
#endif
}
void main()
{
#ifdef PROJECTOR
    // a projected read is fetched before the program runs; a divide here would make it wait on the fetch. behind the
    // projector the divide mirrors the image (a shadow on the ceiling above its pawn), so those pixels read the clamped edge
    vec4 p = v_proj.z > 0.0 ? texture2DProj(t0, v_proj) : texture2D(t0, vec2(-1.0, -1.0));
    vec3 rgb = p.rgb;
    float alpha = p.a;
#ifdef BASE
    vec4 b = texture2D(t2, v_uvB);
#if PROJ_BASE == 1
    rgb = p.rgb * b.rgb * 2.0;
#elif PROJ_BASE == 2
    rgb = mix(b.rgb, p.rgb, p.a);
#elif PROJ_BASE == 4
    rgb = p.rgb * b.rgb * 4.0;
#endif
#endif
    vec3 fade = vec3(v_atten) * v_color.rgb;
    float fadeAlpha = v_atten * v_color.a;
    float stages = 1.0;
#ifdef GRADIENT
    vec4 g = texture2D(t8, v_grad);
    fade *= g.rgb;
    fadeAlpha *= g.a;
    stages = 2.0;
#endif
#if PROJ_FB == 2
    alpha *= fadeAlpha;
#elif PROJ_FB == 3
    rgb *= fade;
#elif PROJ_FB == 4
    rgb *= fade * stages * 2.0;
    alpha *= fadeAlpha;
#else
    rgb = mix(vec3(0.5), rgb, fade);
#endif
    vec4 o = vec4(fogged(rgb), alpha);
#ifdef ALPHA_TEST
    if (o.a < u_fp[0].x)
        discard;
#endif
    gl_FragColor = o;
#else
    vec4 c = v_color;
    float baseAlpha = 1.0;
    float emission = 0.0;
    vec3 unlit = vec3(0.0);
#ifdef TEX
    vec4 a = texture2D(t0, v_uv);
    baseAlpha = a.a;
#ifdef COMBINE
    vec4 b = texture2D(t2, v_uvB);
#if MASK_SOURCE == 2
    vec4 m = vec4(u_fp[1].w);
#elif MASK_SOURCE == 3
    vec4 m = a;
#elif MASK_SOURCE == 0
#ifdef MASK
    vec4 m = texture2D(t3, v_uvM);
#else
    vec4 m = vec4(1.0);
#endif
#ifdef INVERT_MASK
    m = 1.0 - m;
#endif
#else
    vec4 m = v_color;
#endif
    vec3 rgb = a.rgb;
#if COMBINE_OP == 1
    rgb = b.rgb;
#elif COMBINE_OP == 2
    rgb = a.rgb * b.rgb;
#elif COMBINE_OP == 3
    rgb = a.rgb + b.rgb;
#elif COMBINE_OP == 4
    rgb = a.rgb - b.rgb;
#elif COMBINE_OP == 5
    rgb = mix(a.rgb, b.rgb, m.a);
#elif COMBINE_OP == 6
    rgb = a.rgb + b.rgb * m.a;
#elif COMBINE_OP == 7
    rgb = m.rgb;
#endif
    float alpha = m.a;
#if ALPHA_OP == 1
    alpha = a.a * b.a;
#elif ALPHA_OP == 2
    alpha = a.a + b.a;
#elif ALPHA_OP == 3
    alpha = a.a;
#elif ALPHA_OP == 4
    alpha = b.a;
#elif ALPHA_OP == 5
    alpha = mix(a.a, b.a, m.a);
#endif
    a = vec4(rgb * u_fp[0].y, alpha);
    emission = m.a;
    unlit = a.rgb;
#endif
#if PARTICLE_MODE == 2
    a = mix(a, texture2D(t0, v_uv2), v_color.a);
    c.a = 1.0;
#elif PARTICLE_MODE == 1
    a.rgb = mix(v_color.rgb, a.rgb, v_color.a);
    c.rgb = vec3(1.0);
#endif
#ifdef OPACITY
    a.a = texture2D(t11, v_uvO).a;
#elif defined(IGNORE_TEX_ALPHA)
    a.a = 1.0;
#endif
    c *= a;
#endif
#if TERRAIN_WEIGHT == 1
    c.rgb *= texture2D(t3, v_uv2).a;
#elif TERRAIN_WEIGHT == 2
    c.a *= texture2D(t3, v_uv2).a;
#endif
#ifdef LIGHTMAP
    c.rgb *= texture2D(t1, v_uv2).rgb;
#endif
#ifdef MODULATE_2X
    c.rgb *= 2.0;
#endif
#ifdef MASK_EMISSION
    c.rgb = mix(c.rgb, unlit, emission);
#endif
#ifdef DENV
    {
        vec4 b = bump();
#ifdef DENV_CUBE
        vec3 e = textureCube(t12c, v_env).rgb;
#else
        vec3 e = texture2D(t12, v_env.xy + b.rg * u_fp[2].x).rgb;
#endif
#ifdef BUMP_LUMA
        e *= clamp(b.a * u_fp[2].y + u_fp[2].z, 0.0, 1.0);
#endif
#if DENV_OP == 1
        c.rgb = c.rgb + e;
#else
        c.rgb = c.rgb * e * 2.0;
#endif
    }
#endif
#ifdef SENV
    {
        vec4 b = bump();
#ifdef SENV_CUBE
        vec3 e = textureCube(t14c, v_senv).rgb;
#else
        vec3 e = texture2D(t14, v_senv.xy + b.rg * u_fp[2].w).rgb;
#endif
#ifdef BUMP
        e *= clamp(b.a * u_fp[3].x + u_fp[3].y, 0.0, 1.0);
#endif
#if S_OP == 0
        c.rgb += e * v_color.rgb;
#elif S_OP == 1
        c.rgb += e;
#elif defined(S_MASK_FROM_BASE)
        c.rgb += e * baseAlpha;
#elif defined(S_MASK)
        c.rgb += e * texture2D(t15, v_uvSM).a;
#else
        c.rgb += e;
#endif
    }
#endif
#ifdef DETAIL
    c.rgb = clamp(c.rgb * texture2D(t10, v_uvD).rgb * 2.0, 0.0, 1.0);
#endif
#ifdef EMISSIVE
#ifdef EMISSIVE_MASK
    c.rgb = mix(c.rgb, texture2D(t4, v_uvE).rgb, texture2D(t5, v_uvEM).a);
#else
    c.rgb = texture2D(t4, v_uvE).rgb;
#endif
#endif
#ifdef EMISSIVE_COLOR
    c.rgb = u_fp[4].rgb;
#endif
#ifdef CUBE_MASK
    float cubeMask = texture2D(t7, v_uvCM).a;
#else
    float cubeMask = 1.0;
#endif
#ifdef CUBE
    c.rgb += textureCube(t6, v_refl).rgb * cubeMask;
#endif
#ifdef ENV
    c.rgb += texture2D(t9, v_refl.xy).rgb * cubeMask;
#endif
    c.rgb = fogged(c.rgb);
#ifdef ALPHA_TEST
    if (c.a < u_fp[0].x)
        discard;
#endif
    gl_FragColor = c;
#endif
}
)";

struct FTexture
{
    GLuint Id = 0;
    GLenum Target = GL_TEXTURE_2D;
    Format Fmt = Format::BGRA8;
    int Mips = 1;
    GLint WrapS = -1, WrapT = -1;
    int Width = 0, Height = 0;
};

struct FTarget
{
    FTexture Color;
    GLuint Framebuffer = 0;
    GLuint Depth = 0;
    int Width = 0, Height = 0;      // the size the game sees
    float Scale = 1.f;              // its storage's size against that
    int StoreW = 0, StoreH = 0;
};

struct FProgram
{
    GLuint Id = 0;
    GLint Matrix, Tint, Rows, Flip, Params;
    GLint LocalToWorld, LocalToCamera, CameraToWorld, Eye, GlobalColor, Ambient, Lights, Terrain, Proj, Gen, EnvUV;
    GLint Location[AttribCount]; // -1 for an input the program does not declare
    // what each uniform last got: vitagl keeps values per program, and any upload makes the draw copy a whole buffer
    std::vector<float> Last[16];
    unsigned Epoch = 0;
};

// bumped by every framebuffer bind: a new scene gets every uniform again, as vitagl sets no buffers for one
unsigned GUniformEpoch = 1;

void BindFramebuffer(GLuint Framebuffer)
{
    glBindFramebuffer(GL_FRAMEBUFFER, Framebuffer);
    GUniformEpoch++;
}

// sets a program's uniform only when its values changed since the program last had them
void UploadUniform(FProgram& P, int Slot, GLint Location, const float* Values, int Floats, bool bMatrix = false)
{
    if (Location < 0)
        return;
    if (P.Epoch != GUniformEpoch)
    {
        P.Epoch = GUniformEpoch;
        for (std::vector<float>& Last : P.Last)
            Last.clear();
    }
    std::vector<float>& Last = P.Last[Slot];
    if (static_cast<int>(Last.size()) == Floats && memcmp(Last.data(), Values, static_cast<size_t>(Floats) * sizeof(float)) == 0)
        return;
    Last.assign(Values, Values + Floats);
    if (bMatrix)
        glUniformMatrix4fv(Location, 1, GL_FALSE, Values);
    else
        glUniform4fv(Location, Floats / 4, Values);
}

// a program is told apart by its fragment work and its vertex work
struct FProgramKey
{
    uint64_t Fragment, Vertex;
    bool operator==(const FProgramKey& Other) const { return Fragment == Other.Fragment && Vertex == Other.Vertex; }
};
struct FProgramKeyHash
{
    size_t operator()(const FProgramKey& K) const { return std::hash<uint64_t>()(K.Fragment * 0x9e3779b97f4a7c15ull ^ K.Vertex); }
};

std::unordered_map<FProgramKey, FProgram, FProgramKeyHash> GPrograms;

// a buffer from CreateBuffer
struct FBuffer
{
    GLuint Id = 0;
    int Bytes = 0;
    // a 32 bit index buffer's 16 bit twin, made on its first draw when every index fits; the game thread checks once
    GLuint Narrow = 0;
    bool NarrowChecked = false;
};

// buffers refilled for vertices that live for one draw
GLuint TransientBuffer()
{
    static GLuint Ring[16] = {};
    static int Next = 0;
    GLuint& Id = Ring[Next];
    Next = (Next + 1) % 16;
    if (!Id)
        glGenBuffers(1, &Id);
    return Id;
}

// what a draw's vertex program does, and the inputs it reads
struct FVertexFeatures
{
    bool Attr[AttribCount] = {};
    int ColorSource = 0;
    int Lights = 0; // the loop's length, the light count rounded up to a power of two
    int Projector = 0;
    bool Lit = false, StaticAdd = false, Terrain = false, ProjAtten = false;
    bool CubeReflect = false, CubeGen = false, DiffuseGen = false, SpecGen = false, CoordsGen = false, CoordsToRefl = false, Camera = false;
    int UVSplit = 0;
};

FVertexFeatures VertexFeatures(const DrawState& S, const Geometry& G)
{
    const VertexWork& W = S.Work;
    FVertexFeatures F;
    F.ColorSource = W.ColorSource;
    F.Lit = W.Lit;
    if (F.Lit)
    {
        F.StaticAdd = W.StaticAdd;
        while (F.Lights < W.NumLights)
            F.Lights = F.Lights ? F.Lights * 2 : 1;
    }
    F.Terrain = W.Terrain;
    F.Projector = S.ProjectorFB >= 0 ? W.Projector : 0;
    F.ProjAtten = F.Projector == 2 && W.ProjectorAtten;
    F.CubeReflect = W.CubeReflect;
    F.CubeGen = W.CubeReflect && W.CubeGen.On;
    F.DiffuseGen = W.DiffuseGen.On;
    F.SpecGen = W.SpecGen.On;
    F.CoordsGen = W.CoordsGen.On;
    F.CoordsToRefl = F.CoordsGen && W.CoordsToRefl;
    F.Camera = F.CubeGen || F.DiffuseGen || F.SpecGen || F.CoordsGen;
    const auto Present = [&](Attrib A) { return G.Attribs[A].Type != AttribType::None; };
    F.Attr[AttribPosition] = Present(AttribPosition);
    F.Attr[AttribNormal] = Present(AttribNormal) && (F.Lit || F.ProjAtten || F.CubeReflect || F.Camera);
    F.Attr[AttribDiffuse] = Present(AttribDiffuse) && F.ColorSource == 1;
    F.Attr[AttribSpecular] = Present(AttribSpecular) && F.ColorSource == 2;
    F.Attr[AttribUV] = Present(AttribUV);
    F.Attr[AttribUV2] = Present(AttribUV2);
    F.Attr[AttribProjector] = Present(AttribProjector) && F.Projector == 1;
    F.UVSplit = F.Attr[AttribUV] && F.Attr[AttribUV2] && !F.Terrain ? W.UVSplit : 0;
    return F;
}

uint64_t VertexKey(const FVertexFeatures& F)
{
    uint64_t K = 0;
    int Bit = 0;
    const auto Put = [&](uint64_t Value, int Bits)
    {
        K |= (Value & ((1ull << Bits) - 1)) << Bit;
        Bit += Bits;
    };
    for (int i = 0; i < AttribCount; i++)
        Put(F.Attr[i], 1);
    Put(F.ColorSource, 2);
    Put(F.Lit, 1);
    Put(F.Lights, 5);
    Put(F.StaticAdd, 1);
    Put(F.Terrain, 1);
    Put(F.Projector, 2);
    Put(F.ProjAtten, 1);
    Put(F.CubeReflect, 1);
    Put(F.CubeGen, 1);
    Put(F.DiffuseGen, 1);
    Put(F.SpecGen, 1);
    Put(F.CoordsGen, 1);
    Put(F.CoordsToRefl, 1);
    // last, so the keys made before it keep their bits
    Put(F.UVSplit, 2);
    return K;
}

std::string VertexDefines(const FVertexFeatures& F)
{
    std::string D;
    const auto Flag = [&](bool On, const char* Name)
    {
        if (On)
            D += std::string("#define ") + Name + "\n";
    };
    const auto Value = [&](const char* Name, int V)
    {
        D += std::string("#define ") + Name + " " + std::to_string(V) + "\n";
    };
    static const char* const Names[AttribCount] = {"A_POS", "A_NORMAL", "A_DIFFUSE", "A_SPECULAR", "A_UV", "A_UV2", "A_PROJ"};
    for (int i = 0; i < AttribCount; i++)
        Flag(F.Attr[i], Names[i]);
    Value("COLOR_SOURCE", F.ColorSource);
    Flag(F.Lit, "LIT");
    Value("N_LIGHTS", F.Lights);
    Flag(F.StaticAdd, "STATIC_ADD");
    Flag(F.Terrain, "TERRAIN");
    Value("PROJ_MODE", F.Projector);
    Flag(F.ProjAtten, "PROJ_ATTEN");
    Flag(F.CubeReflect, "CUBE_REFLECT");
    Flag(F.CubeGen, "CUBE_GEN");
    Flag(F.DiffuseGen, "DIFFUSE_GEN");
    Flag(F.SpecGen, "SPEC_GEN");
    Flag(F.CoordsGen, "COORDS_GEN");
    Flag(F.CoordsToRefl, "COORDS_TO_REFL");
    Flag(F.UVSplit == 1, "BASE_FROM_UV2");
    Flag(F.UVSplit == 2, "SECOND_FROM_UV2");
    Flag(F.Camera, "CAMERA");
    Flag(F.Lit || F.ProjAtten || (F.CubeReflect && !F.CubeGen), "WORLD");
    return D;
}
FTarget* GCurrentTarget = nullptr;
int GViewportX, GViewportY, GViewportW = ScreenWidth, GViewportH = ScreenHeight;
bool GOpen = false;
// d3d shares the window's depth stencil surface with every target its size, so those targets start with the stencil
// the window was last cleared to. vitaGL starts each target with stencil 0, so a screen sized target is given it.
unsigned GWindowStencil = 0;

int TargetWidth() { return GCurrentTarget ? GCurrentTarget->Width : ScreenWidth; }
int TargetHeight() { return GCurrentTarget ? GCurrentTarget->Height : ScreenHeight; }

// gl counts rows from the bottom of the window; a render target is drawn upside down, so its rows count from the top
int GlY(int Y, int H) { return GCurrentTarget ? Y : TargetHeight() - (Y + H); }

// the 3d world draws to screen sized targets; on the vita they are stored smaller and stretched at present, which saves
// gpu time. the scale follows the gpu: UpdateDynamicScale (game thread) picks one from how long frames wait on the gpu
// and display, and the render thread restores the targets at it between frames. ux0:data/deltasquad/renderscale holds
// a fixed scale instead (1 is the full 960x544).
constexpr float MinScale = 0.75f, MaxScale = 1.f, ScaleStep = 0.0625f;
std::atomic<float> GWantedScale{0.875f};
float GAppliedScale = 0.875f;
bool GFixedScale = false;
// the screen sized targets, restored when the scale changes (render thread)
std::vector<FTarget*> GScreenTargets;

float RenderScale()
{
    static bool Read = false;
    if (!Read)
    {
        Read = true;
        if (FILE* F = fopen("ux0:data/deltasquad/renderscale", "rb"))
        {
            float Value;
            if (fscanf(F, "%f", &Value) == 1 && Value >= 0.5f && Value <= 1.f)
            {
                GAppliedScale = Value;
                GWantedScale = Value;
                GFixedScale = true;
            }
            fclose(F);
        }
        VitaLog("VitaGfx: screen sized targets stored at %.2f scale (%dx%d), %s", GAppliedScale, static_cast<int>(ScreenWidth * GAppliedScale + 0.5f),
            static_cast<int>(ScreenHeight * GAppliedScale + 0.5f), GFixedScale ? "fixed by the renderscale file" : "following the gpu");
    }
    return GAppliedScale;
}

// a span of the game's pixels in the current target's stored pixels
void StoredSpan(int At, int Size, int& OutAt, int& OutSize)
{
    const float S = GCurrentTarget ? GCurrentTarget->Scale : 1.f;
    if (S == 1.f)
    {
        OutAt = At;
        OutSize = Size;
        return;
    }
    OutAt = static_cast<int>(At * S + 0.5f);
    OutSize = static_cast<int>((At + Size) * S + 0.5f) - OutAt;
}

// where vitaGL leaves what it compiles; those files have no checksum, so they move to the shader pack at once and none
// from before is ever read
const char* const ShaderCachePath = "ux0:data/shader_cache/DLTA00001";

std::string CompiledPath(bool bFragment, uint64_t Hash)
{
    char Path[160];
    snprintf(Path, sizeof(Path), "%s/v2/%s/%02X/%llX.gxp", ShaderCachePath, bFragment ? "f" : "v", static_cast<unsigned>(Hash >> 56), Hash);
    return Path;
}

// a program's two shaders. vitaGL translates and compiles a pair together when the program links, so both come from the
// shader pack or both are compiled.
struct FShaderPair
{
    GLuint   Vertex = 0, Fragment = 0;
    uint64_t Hash[2] = {};
    bool     bKept = false;

    FShaderPair(const std::string& VertexSource, const std::string& FragmentSource)
    {
        Vertex = glCreateShader(GL_VERTEX_SHADER);
        Fragment = glCreateShader(GL_FRAGMENT_SHADER);
        const std::string* Sources[2] = {&VertexSource, &FragmentSource};
        const GLuint Shaders[2] = {Vertex, Fragment};
        std::string Programs[2];
        bKept = true;
        for (int i = 0; i < 2; i++)
        {
            Hash[i] = shaderpack::Hash(Sources[i]->data(), Sources[i]->size());
            bKept = bKept && shaderpack::Find(i == 1, Hash[i], Programs[i]) && DropBindings(Programs[i]);
        }
        for (int i = 0; i < 2; i++)
        {
            if (bKept)
            {
                glShaderBinary(1, &Shaders[i], 0, Programs[i].data(), static_cast<GLsizei>(Programs[i].size()));
                continue;
            }
            sceIoRemove(CompiledPath(i == 1, Hash[i]).c_str());
            const GLchar* Text = Sources[i]->c_str();
            glShaderSource(Shaders[i], 1, &Text, nullptr);
            glCompileShader(Shaders[i]);
        }
    }

    // after the link, which is when vitaGL compiled them and wrote its files
    void Keep() const
    {
        for (int i = 0; i < 2 && !bKept; i++)
        {
            const std::string Path = CompiledPath(i == 1, Hash[i]);
            const SceUID File = sceIoOpen(Path.c_str(), SCE_O_RDONLY, 0);
            if (File < 0)
                continue;
            std::string Data(static_cast<size_t>(std::max<SceOff>(sceIoLseek(File, 0, SCE_SEEK_END), 0)), '\0');
            sceIoLseek(File, 0, SCE_SEEK_SET);
            const bool bRead = sceIoRead(File, &Data[0], Data.size()) == static_cast<int>(Data.size());
            sceIoClose(File);
            std::string Check = Data;
            if (bRead && DropBindings(Check))
                shaderpack::Store(i == 1, Hash[i], Data.data(), static_cast<uint32_t>(Data.size()));
            sceIoRemove(Path.c_str());
        }
    }

private:
    // vitaGL's file is the matrix uniforms' count and indices, the pair's bindings, then the program; glShaderBinary
    // takes it without the bindings, which only matter while compiling. false if no program is where it should be.
    static bool DropBindings(std::string& Data)
    {
        constexpr size_t BindingsSize = 12 * 64 + 12;
        uint32_t Matrices = 0;
        if (Data.size() < 4)
            return false;
        memcpy(&Matrices, Data.data(), 4);
        const size_t Head = 4 + static_cast<size_t>(Matrices) * 4;
        if (Matrices > 256 || Data.size() < Head + BindingsSize + 64 || memcmp(Data.data() + Head + BindingsSize, "GXP", 4) != 0)
            return false;
        Data.erase(Head, BindingsSize);
        return true;
    }
};

// the bits of a draw's state that change which program it needs
uint64_t FragmentKey(const DrawState& S)
{
    uint64_t K = 0;
    int Bit = 0;
    const auto Put = [&](uint64_t Value, int Bits)
    {
        K |= (Value & ((1ull << Bits) - 1)) << Bit;
        Bit += Bits;
    };
    const bool Projector = S.ProjectorFB >= 0;
    Put(Projector, 1);
    if (Projector)
    {
        Put(S.ProjectorFB, 3);
        Put(S.Texture2 != nullptr, 1);
        Put(S.ProjectorBase, 3);
        Put(S.Gradient != nullptr, 1);
        Put(S.Fog, 1);
        Put(S.AlphaRef >= 0.f, 1);
        return K;
    }
    const bool Combine = S.Texture && S.Texture2 && S.CombineOp >= 0;
    Put(S.Texture != nullptr, 1);
    Put(Combine, 1);
    Put(Combine ? S.CombineOp : 0, 3);
    Put(Combine ? S.AlphaOp : 0, 3);
    Put(Combine ? S.MaskSource : 0, 2);
    Put(S.MaskTexture != nullptr, 1);
    Put(S.InvertMask, 1);
    Put(S.Texture ? S.ParticleMode : 0, 2);
    Put(S.Opacity != nullptr, 1);
    Put(S.IgnoreTextureAlpha, 1);
    Put(S.MaskTexture ? S.TerrainWeight : 0, 2);
    Put(S.Lightmap != nullptr, 1);
    Put(S.Modulate2X, 1);
    Put(S.MaskEmission, 1);
    Put(S.DiffuseEnv != nullptr, 1);
    Put(S.DiffuseEnvCube, 1);
    Put(S.DiffuseEnvOp, 1);
    Put(S.Bump != nullptr, 1);
    Put(S.BumpLuma, 1);
    Put(S.SpecEnv != nullptr, 1);
    Put(S.SpecEnvCube, 1);
    Put(S.SpecOp, 2);
    Put(S.SpecMask != nullptr, 1);
    Put(S.SpecMaskFromBase, 1);
    Put(S.Detail != nullptr, 1);
    Put(S.Emissive != nullptr, 1);
    Put(S.EmissiveMask != nullptr, 1);
    Put(S.EmissiveColorEnable, 1);
    Put(S.Cube != nullptr, 1);
    Put(S.CubeMask != nullptr, 1);
    Put(S.EnvTexture != nullptr, 1);
    Put(S.Fog, 1);
    Put(S.AlphaRef >= 0.f, 1);
    return K;
}

std::string Defines(const DrawState& S)
{
    std::string D;
    const auto Flag = [&](bool On, const char* Name)
    {
        if (On)
            D += std::string("#define ") + Name + "\n";
    };
    const auto Value = [&](const char* Name, int V)
    {
        D += std::string("#define ") + Name + " " + std::to_string(V) + "\n";
    };
    Flag(S.Fog, "FOG");
    Flag(S.AlphaRef >= 0.f, "ALPHA_TEST");
    if (S.ProjectorFB >= 0)
    {
        Flag(true, "PROJECTOR");
        Value("PROJ_FB", S.ProjectorFB);
        Flag(S.Texture2 != nullptr, "BASE");
        Value("PROJ_BASE", S.ProjectorBase);
        Flag(S.Gradient != nullptr, "GRADIENT");
        Flag(S.Texture2 != nullptr, "V_UVB");
        Flag(true, "V_PROJ");
        Flag(S.Gradient != nullptr, "V_GRAD");
        Flag(S.Fog, "V_FOG");
        return D;
    }
    const bool Combine = S.Texture && S.Texture2 && S.CombineOp >= 0;
    Flag(S.Texture != nullptr, "TEX");
    Flag(Combine, "COMBINE");
    Value("COMBINE_OP", Combine ? S.CombineOp : 0);
    Value("ALPHA_OP", Combine ? S.AlphaOp : 0);
    Value("MASK_SOURCE", Combine ? S.MaskSource : 0);
    Flag(S.MaskTexture != nullptr, "MASK");
    Flag(S.InvertMask, "INVERT_MASK");
    Value("PARTICLE_MODE", S.Texture ? S.ParticleMode : 0);
    Flag(S.Opacity != nullptr, "OPACITY");
    Flag(S.IgnoreTextureAlpha, "IGNORE_TEX_ALPHA");
    Value("TERRAIN_WEIGHT", S.MaskTexture ? S.TerrainWeight : 0);
    Flag(S.Lightmap != nullptr, "LIGHTMAP");
    Flag(S.Modulate2X, "MODULATE_2X");
    Flag(S.MaskEmission, "MASK_EMISSION");
    Flag(S.DiffuseEnv != nullptr, "DENV");
    Flag(S.DiffuseEnvCube, "DENV_CUBE");
    Value("DENV_OP", S.DiffuseEnvOp);
    Flag(S.Bump != nullptr, "BUMP");
    Flag(S.BumpLuma, "BUMP_LUMA");
    Flag(S.SpecEnv != nullptr, "SENV");
    Flag(S.SpecEnvCube, "SENV_CUBE");
    Value("S_OP", S.SpecOp);
    Flag(S.SpecMask != nullptr, "S_MASK");
    Flag(S.SpecMaskFromBase, "S_MASK_FROM_BASE");
    Flag(S.Detail != nullptr, "DETAIL");
    Flag(S.Emissive != nullptr, "EMISSIVE");
    Flag(S.EmissiveMask != nullptr, "EMISSIVE_MASK");
    Flag(S.EmissiveColorEnable, "EMISSIVE_COLOR");
    Flag(S.Cube != nullptr, "CUBE");
    Flag(S.CubeMask != nullptr, "CUBE_MASK");
    Flag(S.EnvTexture != nullptr, "ENV");
    Flag(S.Texture != nullptr, "V_UV");
    Flag(S.Lightmap || (S.MaskTexture && S.TerrainWeight) || (S.Texture && S.ParticleMode == 2), "V_UV2");
    Flag(Combine, "V_UVB");
    Flag(S.MaskTexture != nullptr, "V_UVM");
    Flag(S.Emissive != nullptr, "V_UVE");
    Flag(S.EmissiveMask != nullptr, "V_UVEM");
    Flag(S.CubeMask != nullptr, "V_UVCM");
    Flag(S.Cube || S.EnvTexture, "V_REFL");
    Flag(S.Fog, "V_FOG");
    Flag(S.Detail != nullptr, "V_UVD");
    Flag(S.Opacity != nullptr, "V_UVO");
    Flag(S.DiffuseEnv != nullptr, "V_ENV");
    Flag(S.Bump != nullptr, "V_UVBUMP");
    Flag(S.SpecEnv != nullptr, "V_SENV");
    Flag(S.SpecMask != nullptr, "V_UVSM");
    return D;
}

// programs are built ahead of their first draw while the render thread waits for the game: the keys come from a list
// shipped in the package (first-seen order from test runs) and one on the card that gains each new key a run builds
std::vector<FProgramKey> GPrebuild;
size_t GPrebuildNext = 0;
std::unordered_map<FProgramKey, bool, FProgramKeyHash> GListedKeys;
unsigned long long GPrebuildUs = 0;
unsigned GPrebuilt = 0;
bool GPrebuilding = false;
// ux0:data/deltasquad/prebuildall keeps building ahead past slow builds, to fill the shader cache with every listed key
bool GPrebuildAll = false;
const char* const LearnedKeysPath = "ux0:data/deltasquad/programkeys.txt";

void LoadProgramKeys(const char* Path)
{
    FILE* File = fopen(Path, "rb");
    if (!File)
        return;
    unsigned long long Fragment, Vertex;
    while (fscanf(File, "%llx %llx", &Fragment, &Vertex) == 2)
    {
        const FProgramKey Key = {Fragment, Vertex};
        if (GListedKeys.emplace(Key, true).second)
            GPrebuild.push_back(Key);
    }
    fclose(File);
}

void NoteProgramKey(const FProgramKey& Key)
{
    if (!GListedKeys.emplace(Key, true).second)
        return;
    if (FILE* File = fopen(LearnedKeysPath, "ab"))
    {
        fprintf(File, "%016llx %016llx\n", static_cast<unsigned long long>(Key.Fragment), static_cast<unsigned long long>(Key.Vertex));
        fclose(File);
    }
}

// the draw state and vertex features a key was made from; textures only need to be present, so they point at a stand-in
void DecodeProgramKey(const FProgramKey& Key, DrawState& S, FVertexFeatures& F)
{
    static int StandIn;
    void* const Present = &StandIn;
    uint64_t K = Key.Fragment;
    const auto Get = [&](int Bits) -> int
    {
        const int V = static_cast<int>(K & ((1ull << Bits) - 1));
        K >>= Bits;
        return V;
    };
    const auto Tex = [&](void*& Field) { Field = Get(1) ? Present : nullptr; };
    S.ProjectorFB = -1;
    S.CombineOp = -1;
    S.AlphaRef = -1.f;
    if (Get(1))
    {
        S.ProjectorFB = Get(3);
        Tex(S.Texture2);
        S.ProjectorBase = Get(3);
        Tex(S.Gradient);
        S.Fog = Get(1);
        S.AlphaRef = Get(1) ? 0.f : -1.f;
    }
    else
    {
        Tex(S.Texture);
        const bool Combine = Get(1);
        const int CombineOp = Get(3);
        S.AlphaOp = Get(3);
        S.MaskSource = Get(2);
        if (Combine)
        {
            S.Texture2 = Present;
            S.CombineOp = CombineOp;
        }
        Tex(S.MaskTexture);
        S.InvertMask = Get(1);
        S.ParticleMode = Get(2);
        Tex(S.Opacity);
        S.IgnoreTextureAlpha = Get(1);
        S.TerrainWeight = Get(2);
        Tex(S.Lightmap);
        S.Modulate2X = Get(1);
        S.MaskEmission = Get(1);
        Tex(S.DiffuseEnv);
        S.DiffuseEnvCube = Get(1);
        S.DiffuseEnvOp = Get(1);
        Tex(S.Bump);
        S.BumpLuma = Get(1);
        Tex(S.SpecEnv);
        S.SpecEnvCube = Get(1);
        S.SpecOp = Get(2);
        Tex(S.SpecMask);
        S.SpecMaskFromBase = Get(1);
        Tex(S.Detail);
        Tex(S.Emissive);
        Tex(S.EmissiveMask);
        S.EmissiveColorEnable = Get(1);
        Tex(S.Cube);
        Tex(S.CubeMask);
        Tex(S.EnvTexture);
        S.Fog = Get(1);
        S.AlphaRef = Get(1) ? 0.f : -1.f;
    }
    K = Key.Vertex;
    for (int i = 0; i < AttribCount; i++)
        F.Attr[i] = Get(1);
    F.ColorSource = Get(2);
    F.Lit = Get(1);
    F.Lights = Get(5);
    F.StaticAdd = Get(1);
    F.Terrain = Get(1);
    F.Projector = Get(2);
    F.ProjAtten = Get(1);
    F.CubeReflect = Get(1);
    F.CubeGen = Get(1);
    F.DiffuseGen = Get(1);
    F.SpecGen = Get(1);
    F.CoordsGen = Get(1);
    F.CoordsToRefl = Get(1);
    F.UVSplit = Get(2);
    F.Camera = F.CubeGen || F.DiffuseGen || F.SpecGen || F.CoordsGen;
}

FProgram& ProgramFor(const DrawState& S, const FVertexFeatures& F);

}

bool port::gfx::vgl::PrebuildPending()
{
    return GOpen && GPrebuildNext < GPrebuild.size();
}

void port::gfx::vgl::PrebuildOne()
{
    // vitaGL keeps a linked program's code on the newlib heap; building ahead stops while the heap is low
    const struct mallinfo Heap = mallinfo();
    const size_t HeapFree = _newlib_heap_size_user - static_cast<size_t>(Heap.uordblks);
    if (HeapFree < 24u * 1024 * 1024)
    {
        VitaLog("VitaGfx: building ahead stopped after %u programs (%llu ms), heap free %u KB", GPrebuilt, GPrebuildUs / 1000,
            static_cast<unsigned>(HeapFree / 1024));
        GPrebuildNext = GPrebuild.size();
        GPrebuilt = 0;
        return;
    }
    while (GPrebuildNext < GPrebuild.size())
    {
        const FProgramKey Key = GPrebuild[GPrebuildNext++];
        if (GPrograms.count(Key))
            continue;
        DrawState S{};
        FVertexFeatures F;
        DecodeProgramKey(Key, S, F);
        // a key from an older build that no longer decodes to itself is skipped
        if (FragmentKey(S) != Key.Fragment || VertexKey(F) != Key.Vertex)
            continue;
        const unsigned long long Start = sceKernelGetProcessTimeWide();
        GPrebuilding = true;
        ProgramFor(S, F);
        GPrebuilding = false;
        const unsigned long long Us = sceKernelGetProcessTimeWide() - Start;
        GPrebuildUs += Us;
        // a slow build was compiled rather than read from the cache, or its read waited on the card while the game
        // loaded; after three, the compiler is left to draws, as before building ahead
        static int SlowBuilds = 0;
        if (Us > 300000)
        {
            VitaLog("VitaGfx: slow build ahead: program %016llx %016llx took %llu ms", static_cast<unsigned long long>(Key.Fragment),
                static_cast<unsigned long long>(Key.Vertex), Us / 1000);
            if (++SlowBuilds >= 3 && !GPrebuildAll)
            {
                VitaLog("VitaGfx: building ahead stopped after three slow builds");
                GPrebuildNext = GPrebuild.size();
                return;
            }
        }
        GPrebuilt++;
        break;
    }
    if (GPrebuildNext >= GPrebuild.size() && GPrebuilt)
        VitaLog("VitaGfx: %u programs built ahead in %llu ms of render thread idle time", GPrebuilt, GPrebuildUs / 1000);
}

namespace {

FProgram& ProgramFor(const DrawState& S, const FVertexFeatures& F)
{
    const FProgramKey Key = {FragmentKey(S), VertexKey(F)};
    auto Found = GPrograms.find(Key);
    if (Found != GPrograms.end())
        return Found->second;
    // a program not in the shader cache is compiled here, which is slow on the vita; the log shows each one
    const unsigned long long Start = sceKernelGetProcessTimeWide();
    // each stage gets only the defines it reads, so the shader cache shares a stage between programs that differ only
    // in the other stage
    std::string FragmentHead, VaryingHead;
    const std::string All = Defines(S);
    for (size_t Line = 0; Line < All.size();)
    {
        const size_t End = All.find('\n', Line) + 1;
        (All.compare(Line, 10, "#define V_") == 0 ? VaryingHead : FragmentHead) += All.substr(Line, End - Line);
        Line = End;
    }
    const FShaderPair Shaders(VertexDefines(F) + VaryingHead + GVaryings + GVertexSource, FragmentHead + VaryingHead + GVaryings + GFragmentSource);
    FProgram P;
    P.Id = glCreateProgram();
    glAttachShader(P.Id, Shaders.Vertex);
    glAttachShader(P.Id, Shaders.Fragment);
    static const char* const Attributes[AttribCount] = {"a_pos", "a_normal", "a_diffuse", "a_specular", "a_uv", "a_uv2", "a_proj"};
    // vitaGL's bindings assume the declared inputs take the first locations in order
    GLuint Next = 0;
    for (int i = 0; i < AttribCount; i++)
    {
        P.Location[i] = F.Attr[i] ? static_cast<GLint>(Next) : -1;
        if (F.Attr[i])
            glBindAttribLocation(P.Id, Next++, Attributes[i]);
    }
    glLinkProgram(P.Id);
    Shaders.Keep();
    // only a build on demand holds up a frame
    if (!GPrebuilding)
        VitaLogCompile(sceKernelGetProcessTimeWide() - Start);
    NoteProgramKey(Key);
    if (!GPrebuilding)
        VitaLog("VitaGfx: program %u ready in %llu ms (key %016llx %016llx)", static_cast<unsigned>(GPrograms.size() + 1),
        (sceKernelGetProcessTimeWide() - Start) / 1000, static_cast<unsigned long long>(Key.Fragment), static_cast<unsigned long long>(Key.Vertex));
    GLint Ok = 0;
    glGetProgramiv(P.Id, GL_LINK_STATUS, &Ok);
    if (!Ok)
        VitaLog("ERROR: VitaGfx: program link failed for key %016llx %016llx\n", static_cast<unsigned long long>(Key.Fragment), static_cast<unsigned long long>(Key.Vertex));
    glUseProgram(P.Id);
    GPortProgramBinds++;
    // each sampler keeps its own unit
    static const char* const Samplers[] = {"t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7", "t8", "t9", "t10", "t11", "t12", "t13", "t14", "t15"};
    for (int i = 0; i < 16; i++)
    {
        const GLint Location = glGetUniformLocation(P.Id, Samplers[i]);
        if (Location >= 0)
            glUniform1i(Location, i);
    }
    const GLint Cube12 = glGetUniformLocation(P.Id, "t12c");
    if (Cube12 >= 0)
        glUniform1i(Cube12, 12);
    const GLint Cube14 = glGetUniformLocation(P.Id, "t14c");
    if (Cube14 >= 0)
        glUniform1i(Cube14, 14);
    P.Matrix = glGetUniformLocation(P.Id, "u_m");
    P.Tint = glGetUniformLocation(P.Id, "u_tint");
    P.Rows = glGetUniformLocation(P.Id, "u_rows");
    P.Flip = glGetUniformLocation(P.Id, "u_flip");
    P.Params = glGetUniformLocation(P.Id, "u_fp");
    P.LocalToWorld = glGetUniformLocation(P.Id, "u_l2w");
    P.LocalToCamera = glGetUniformLocation(P.Id, "u_l2c");
    P.CameraToWorld = glGetUniformLocation(P.Id, "u_c2w");
    P.Eye = glGetUniformLocation(P.Id, "u_eye");
    P.GlobalColor = glGetUniformLocation(P.Id, "u_gcolor");
    P.Ambient = glGetUniformLocation(P.Id, "u_amb");
    P.Lights = glGetUniformLocation(P.Id, "u_lights");
    P.Terrain = glGetUniformLocation(P.Id, "u_terrain");
    P.Proj = glGetUniformLocation(P.Id, "u_proj");
    P.Gen = glGetUniformLocation(P.Id, "u_gen");
    P.EnvUV = glGetUniformLocation(P.Id, "u_envuv");
    return GPrograms.emplace(Key, P).first->second;
}

// binds a texture to a unit with its wrapping, which gl keeps on the texture itself
void BindTexture(int Unit, void* Handle, bool ClampU, bool ClampV)
{
    if (!Handle)
        return;
    FTexture* T = static_cast<FTexture*>(Handle);
    glActiveTexture(GL_TEXTURE0 + Unit);
    glBindTexture(T->Target, T->Id);
    const GLint S = ClampU ? GL_CLAMP_TO_EDGE : GL_REPEAT;
    const GLint V = ClampV ? GL_CLAMP_TO_EDGE : GL_REPEAT;
    if (T->WrapS != S)
    {
        glTexParameteri(T->Target, GL_TEXTURE_WRAP_S, S);
        T->WrapS = S;
    }
    if (T->WrapT != V)
    {
        glTexParameteri(T->Target, GL_TEXTURE_WRAP_T, V);
        T->WrapT = V;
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

void ApplyDepthStencil(const DrawState& S)
{
    // depth always tests, so writes happen even when the draw does not test
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(S.DepthTest ? GL_LEQUAL : GL_ALWAYS);
    glDepthMask(S.DepthWrite ? GL_TRUE : GL_FALSE);
    // a zeroed state means always and keep, as 8 and 1 do
    const bool Stencil = (S.StencilTest != 0 && S.StencilTest != 8) || S.StencilFail > 1 || S.StencilZFail > 1 || S.StencilPass > 1;
    if (!Stencil)
    {
        glDisable(GL_STENCIL_TEST);
        return;
    }
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(StencilCompare(S.StencilTest), S.StencilRef & 0xff, S.StencilMask & 0xff);
    glStencilOp(StencilOperation(S.StencilFail), StencilOperation(S.StencilZFail), StencilOperation(S.StencilPass));
    glStencilMask(S.StencilWriteMask & 0xff);
}

// a z bias in a perspective view pulls the draw toward the camera by a distance growing with its depth (the vertex
// program, u_flip.y). a fixed step in depth, as before, was 0.02 world units 100 away and 128 at 8000: shadows flickered
// against the floor up close and drew over feet and ledges far off. ux0:data/deltasquad/zbias holds a scale for it.
float DepthBiasScale()
{
    static float Scale = -1.f;
    if (Scale < 0.f)
    {
        Scale = 1.f;
        if (FILE* F = fopen("ux0:data/deltasquad/zbias", "rb"))
        {
            float Value;
            if (fscanf(F, "%f", &Value) == 1 && Value >= 0.f)
                Scale = Value;
            fclose(F);
        }
        VitaLog("VitaGfx: z bias scale %g", Scale);
    }
    return Scale;
}

// the depth (0 to 1) a z bias step moves a draw in a view without perspective
constexpr float FlatDepthBiasStep = 2e-5f;

void ApplyRaster(int Cull)
{
    if (Cull == 0)
        glDisable(GL_CULL_FACE);
    else
    {
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        // drawing a render target upside down turns its winding over
        const bool Clockwise = (Cull == 2) != (GCurrentTarget != nullptr);
        glFrontFace(Clockwise ? GL_CW : GL_CCW);
    }
    int X, Y, W, H;
    StoredSpan(GViewportX, GViewportW, X, W);
    StoredSpan(GViewportY, GViewportH, Y, H);
    glViewport(X, GlY(Y, H), W, H);
}

GLenum PrimMode(Prim P)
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

// the shader wants a coordinate's u and v rows of the three by two matrix
void SplitUV(const float UV[6], float* Rows)
{
    Rows[0] = UV[0]; Rows[1] = UV[2]; Rows[2] = UV[4]; Rows[3] = 0.f;
    Rows[4] = UV[1]; Rows[5] = UV[3]; Rows[6] = UV[5]; Rows[7] = 0.f;
}

bool Compressed(Format F) { return F == Format::DXT1 || F == Format::DXT3 || F == Format::DXT5; }

GLenum CompressedFormat(Format F)
{
    return F == Format::DXT1 ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT : F == Format::DXT3 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
}

// one level of a texture or cube face. signed formats are kept biased by half, as gl has no signed bytes here.
void UploadLevel(FTexture* T, GLenum Target, int Mip, int Width, int Height, const void* Data, int BytesPerRow)
{
    if (Mip == 0)
    {
        T->Width = Width;
        T->Height = Height;
    }
    if (Compressed(T->Fmt))
    {
        const int Rows = (Height + 3) / 4;
        glCompressedTexImage2D(Target, Mip, CompressedFormat(T->Fmt), Width, Height, 0, BytesPerRow * Rows, Data);
        return;
    }
    const uint8_t* Source = static_cast<const uint8_t*>(Data);
    // kept between uploads, so a movie's texture each frame does not allocate and clear a new buffer
    static std::vector<uint8_t> Pixels;
    Pixels.resize(static_cast<size_t>(Width) * Height * 4);
    if (T->Fmt == Format::BGRA8)
    {
        // bgra to rgba a pixel at a time: swap the bytes at 0 and 2
        for (int Y = 0; Y < Height; Y++)
        {
            const uint8_t* Row = Source + static_cast<size_t>(Y) * BytesPerRow;
            uint32_t* Out = reinterpret_cast<uint32_t*>(Pixels.data() + static_cast<size_t>(Y) * Width * 4);
            for (int X = 0; X < Width; X++)
            {
                uint32_t P;
                memcpy(&P, Row + X * 4, 4);
                Out[X] = (P & 0xff00ff00u) | ((P >> 16) & 0xffu) | ((P & 0xffu) << 16);
            }
        }
        glTexImage2D(Target, Mip, GL_RGBA, Width, Height, 0, GL_RGBA, GL_UNSIGNED_BYTE, Pixels.data());
        return;
    }
    for (int Y = 0; Y < Height; Y++)
    {
        const uint8_t* Row = Source + static_cast<size_t>(Y) * BytesPerRow;
        uint8_t* Out = Pixels.data() + static_cast<size_t>(Y) * Width * 4;
        for (int X = 0; X < Width; X++)
        {
            if (T->Fmt == Format::V8U8)
            {
                Out[X * 4 + 0] = Row[X * 2 + 0] ^ 0x80;
                Out[X * 4 + 1] = Row[X * 2 + 1] ^ 0x80;
                Out[X * 4 + 2] = 0x80;
                Out[X * 4 + 3] = 0xff;
            }
            else
            {
                // RGBA8Snorm
                for (int C = 0; C < 4; C++)
                    Out[X * 4 + C] = Row[X * 4 + C] ^ 0x80;
            }
        }
    }
    glTexImage2D(Target, Mip, GL_RGBA, Width, Height, 0, GL_RGBA, GL_UNSIGNED_BYTE, Pixels.data());
}

void InitTextureObject(FTexture* T)
{
    glGenTextures(1, &T->Id);
    glBindTexture(T->Target, T->Id);
    glTexParameteri(T->Target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(T->Target, GL_TEXTURE_MIN_FILTER, T->Mips > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
}

FTexture* MakeTexture(GLenum Target, Format F, int Mips)
{
    FTexture* T = new FTexture;
    T->Target = Target;
    T->Fmt = F;
    T->Mips = Mips;
    InitTextureObject(T);
    return T;
}

void MakeTargetStorage(FTarget* T, int Width, int Height)
{
    const float Scale = Width == ScreenWidth && Height == ScreenHeight ? RenderScale() : 1.f;
    const int StoreW = static_cast<int>(Width * Scale + 0.5f), StoreH = static_cast<int>(Height * Scale + 0.5f);
    // each target holds gxm render target memory, which ran out in the prologue; the log shows how many there are
    if (T->Width != Width || T->Height != Height)
    {
        // gxm memory for a target this size (vitaGL plans 8 scenes for each), and what is left outside vitaGL's pools
        SceGxmRenderTargetParams Params;
        memset(&Params, 0, sizeof(Params));
        Params.width = StoreW;
        Params.height = StoreH;
        Params.scenesPerFrame = 8;
        Params.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
        Params.driverMemBlock = -1;
        unsigned int Bytes = 0;
        sceGxmGetRenderTargetMemSize(&Params, &Bytes);
        SceKernelFreeMemorySizeInfo Free;
        Free.size = sizeof(Free);
        sceKernelGetFreeMemorySize(&Free);
        VitaLog("VitaGfx: render target storage %dx%d stored %dx%d (was %dx%d), %d targets alive; gxm needs %u KB, user ram free %u KB, vitaGL ram free %u KB, cdram free %u KB",
            Width, Height, StoreW, StoreH, T->Width, T->Height, GTargetCount, Bytes / 1024, Free.size_user / 1024,
            static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024), static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024));
    }
    const bool Listed = std::find(GScreenTargets.begin(), GScreenTargets.end(), T) != GScreenTargets.end();
    if (Scale != 1.f || (Width == ScreenWidth && Height == ScreenHeight))
    {
        if (!Listed)
            GScreenTargets.push_back(T);
    }
    else if (Listed)
        GScreenTargets.erase(std::find(GScreenTargets.begin(), GScreenTargets.end(), T));
    // the colour texture keeps the game's size, which texel coordinates into it are divided by
    T->Width = T->Color.Width = Width;
    T->Height = T->Color.Height = Height;
    T->Scale = Scale;
    T->StoreW = StoreW;
    T->StoreH = StoreH;
    glBindTexture(GL_TEXTURE_2D, T->Color.Id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, StoreW, StoreH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindRenderbuffer(GL_RENDERBUFFER, T->Depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, StoreW, StoreH);
    BindFramebuffer(T->Framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, T->Color.Id, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, T->Depth);
    const GLenum Status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (Status != GL_FRAMEBUFFER_COMPLETE)
        VitaLog("ERROR: VitaGfx: render target %dx%d incomplete (0x%04x)", Width, Height, Status);
    BindFramebuffer(GCurrentTarget ? GCurrentTarget->Framebuffer : 0);
}

struct FHwProgram
{
    GLuint Id = 0;
    GLint C, Half, PixelC, TexScale, VertexTexScale, Signed, Bump, AlphaRef;
    unsigned Inputs = 0; // the input registers the vertex program reads
    // the program is built without the alpha test, whose discard costs hidden surface removal; draws that test alpha
    // use a second program with it, built on first use from the kept texts
    std::string VertexText, PixelText, Macros;
    unsigned CubeStages = 0, ColorInputs = 0;
    FHwProgram* AlphaTested = nullptr;
    // the vertex constants the program reads, the highest plus one; only these are copied and uploaded per draw
    int ConstCount = 96;
};

// the engine's blend numbering is d3d's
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

bool Compiled(GLuint Shader)
{
    GLint Ok = 0;
    glGetShaderiv(Shader, GL_COMPILE_STATUS, &Ok);
    return Ok != 0;
}

// an empty stage reads (0, 0, 0, 1) as on d3d, not the texture the last draw left bound
FTexture* EmptyTexture(bool Cube)
{
    static FTexture* Empty[2] = {};
    FTexture*& T = Empty[Cube ? 1 : 0];
    if (!T)
    {
        T = MakeTexture(Cube ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D, Format::BGRA8, 1);
        const uint32_t Black = 0xff000000;
        for (int Face = 0; Face < (Cube ? 6 : 1); Face++)
            UploadLevel(T, Cube ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + Face : GL_TEXTURE_2D, 0, 1, 1, &Black, 4);
    }
    return T;
}

}

namespace {
void RunDrawSelfTest();
bool GInSelfTest = false; // the self test's draws are left out of the draw log
}

namespace {

}

void port::gfx::vgl::Open(int width, int height)
{
    if (GOpen)
        return;
    shaderpack::Open();
    SceIoStat TraceStat;
    // ux0:data/deltasquad/noprebuild turns building ahead off
    if (sceIoGetstat("ux0:data/deltasquad/noprebuild", &TraceStat) < 0)
    {
        LoadProgramKeys("app0:shader_cache/keys.txt");
        LoadProgramKeys(LearnedKeysPath);
        GPrebuildAll = sceIoGetstat("ux0:data/deltasquad/prebuildall", &TraceStat) >= 0;
    }
    VitaLog("VitaGfx: %u program keys to build ahead", static_cast<unsigned>(GPrebuild.size()));
    // the display is the screen's own size; a game size that differs only moves the viewport
    // a frame goes back to the window after its frame effects and visits targets more than once; vitaGL plans one
    // scene per frame for each. measured in GEO_01A: up to 6 window scenes and 7 on one target; 8 is gxm's limit.
    vglSetupRenderTargetScenesNum(8, 8);
    // compiled shaders are kept on the card; named here because vitaGL's title id read is not terminated on vita3k
    sceIoMkdir("ux0:data/shader_cache", 0777);
    vglSetShaderCachePath(ShaderCachePath);
    VitaLog("VitaGfx: starting vitaGL");
    // the result only says whether vitaGL had to lower the resolution to the display's maximum. vitaGL takes all user
    // ram but this much; gxm makes render targets there, and 8 MB ran out on the first level change after the prologue.
    // with 32 MB kept, 27 MB of it stayed free while vitaGL's own pool ran dry (test 8's crash), so 20 MB is kept
    if (vglInitExtended(0, ScreenWidth, ScreenHeight, 20 * 1024 * 1024, SCE_GXM_MULTISAMPLE_NONE))
        VitaLog("VitaGfx: vitaGL lowered the resolution to the display's maximum");
    // vitaGL waits for vblank by default; the vita runs without it
    vglWaitVblankStart(GL_FALSE);
    // counts the frames the display really flips to, for the log
    vglSetDisplayCallback([](void*) { VitaLogDisplayed(); });
    for (GLuint i = 0; i < AttribCount; i++)
        glEnableVertexAttribArray(i);
    GOpen = true;
    VitaLog("VitaGfx: vitaGL open at %dx%d, the game asks for %dx%d", ScreenWidth, ScreenHeight, width, height);
    RunDrawSelfTest();
}

void port::gfx::vgl::SetVSync(bool vsync)
{
    vglWaitVblankStart(vsync ? GL_TRUE : GL_FALSE);
}

void port::gfx::vgl::StartTimedFrame()
{
    if (!GOpen || sceKernelGetProcessTimeWide() < GNextTrace)
        return;
    // the gpu starts the frame idle, so each wait below is this frame's own work
    glFinish();
    GTracing = true;
    static const bool bDraws = [] { FILE* F = fopen("ux0:data/deltasquad/tracedraws", "rb"); if (F) fclose(F); return F != nullptr; }();
    GTraceDraws = bDraws;
    GDrawTimes.clear();
    GSceneDraws = 0;
    GTraceCpu = GTraceGpu = 0;
    GSceneStart = sceKernelGetProcessTimeWide();
    GDrawMark = GSceneStart;
    GTraceLine = "gpu frame (scene: draws, record ms/gpu ms):";
    GTraceLine += GCurrentTarget ? " target" : " screen";
}

FTimedScreenDraw::~FTimedScreenDraw()
{
    if (GTracing && GTraceDraws && GCurrentTarget)
    {
        glFinish();
        const unsigned long long Now = sceKernelGetProcessTimeWide();
        GDrawTimes.emplace_back((Now - GDrawMark) / 1000.f, GLastDrawWhat);
        GDrawMark = Now;
        return;
    }
    if (!GTracing || GCurrentTarget)
        return;
    glFinish();
    const unsigned long long Now = sceKernelGetProcessTimeWide();
    char Part[48];
    snprintf(Part, sizeof(Part), " [%s %d %.1f]", Kind, Count, (Now - GDrawMark) / 1000.0);
    GTraceLine += Part;
    GDrawMark = Now;
}

// game thread, once a shown frame: Waited is how long the frame's end waited for the render thread, gpu and display.
// a frame that keeps waiting is held back by the gpu, so the scale steps down; one that never waits for a few seconds
// steps it up again while memory allows. each change costs the targets' contents for a frame, so changes are spaced.
void port::gfx::vgl::UpdateDynamicScale(unsigned long long WaitedUs)
{
    if (GFixedScale)
        return;
    static double AverageMs = 0.0;
    static unsigned long long LastChange = 0, CalmSince = 0;
    static unsigned Frames = 0;
    const unsigned long long Now = sceKernelGetProcessTimeWide();
    AverageMs = AverageMs * 0.9 + WaitedUs / 1000.0 * 0.1;
    Frames++;
    if (AverageMs > 0.75)
        CalmSince = Now;
    // frames counted since the last change, so the average reflects the current scale
    // changes are spaced so vitaGL can free the old storage between them
    if (Frames < 20 || Now - LastChange < 4000000)
        return;
    const float Current = GWantedScale.load();
    float Next = Current;
    if (AverageMs > 3.0 && Current > MinScale)
        Next = std::max(MinScale, Current - (AverageMs > 8.0 ? 2.f : 1.f) * ScaleStep); // far behind: two steps at once
    else if (Now - CalmSince > 10000000 && Current < MaxScale && Now - LastChange > 10000000)
        Next = std::min(MaxScale, Current + ScaleStep);
    if (Next == Current)
        return;
    VitaLog("VitaGfx: dynamic scale wanted %.4f (frame end waits %.1f ms on average)", Next, AverageMs);
    GWantedScale = Next;
    LastChange = Now;
    CalmSince = Now;
    Frames = 0;
}

float port::gfx::vgl::CurrentScale()
{
    return GAppliedScale;
}

namespace {

void FlushScreenClears();

// vitaGL frees what was deleted four presents later from a list of 16384 per present; past that it writes over the
// next present's list and the matrices after the last. the peak per present goes to the 10 s line.
int GPurgePeak = 0, GPurgePeakAll = 0;

}

// vitaGL's own way out of a failed allocation (gpu_utils.c): with the gpu idle, four collection cycles free everything
// deleted. at a level change the old level's buffers would otherwise stay until four presents later, while the new
// level loads with few presents (cdram fell to 5 MB loading Geo_01a in test 2)
extern "C" int garbage_collector(unsigned int args, void* arg);

void port::gfx::vgl::ReleaseFreed()
{
    const size_t Before = vglMemFree(VGL_MEM_VRAM);
    glFinish();
    for (int i = 0; i < 4; i++)
        garbage_collector(0, nullptr);
    VitaLog("VitaGfx: level change freed %u KB of cdram now (%u KB free), %d frees in the list", static_cast<unsigned>((vglMemFree(VGL_MEM_VRAM) - Before) / 1024),
        static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), frame_elem_purge_idx);
}

void ApplyDepthModeAfterBind(int depthMode);

void port::gfx::vgl::PrepareFrame()
{
    // a new scale for the screen sized targets takes effect between frames, so no frame mixes two. this runs before
    // the frame's first command: its target scenes can replay ahead of its BeginFrame (PlanOrder), and new storage
    // made after they drew lost what they drew (models gone for a frame when the scale changed, tests 7 and 8)
    GPortDrawsCounted++; // frames begun
    float Wanted = GWantedScale.load();
    SceKernelFreeMemorySizeInfo FreeInfo;
    FreeInfo.size = sizeof(FreeInfo);
    // every 10 s, where vitaGL's memory stands: textures and targets go to cdram first and spill to main ram, where
    // the gpu's reads compete with the cpu's
    static unsigned long long NextMemoryLine = 0;
    const unsigned long long FrameStart = sceKernelGetProcessTimeWide();
    if (FrameStart > NextMemoryLine)
    {
        NextMemoryLine = FrameStart + 10000000ull;
        sceKernelGetFreeMemorySize(&FreeInfo);
        VitaLog("VitaGfx: memory free: vitaGL cdram %u KB, ram %u KB, phycont %u KB, budget %u KB; user ram outside vitaGL %u KB; scale %.4f",
            static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024),
            static_cast<unsigned>(vglMemFree(VGL_MEM_PHYCONT) / 1024), static_cast<unsigned>(vglMemFree(VGL_MEM_BUDGET) / 1024),
            static_cast<unsigned>(FreeInfo.size_user / 1024), GAppliedScale);
        static unsigned FramesAtLine = 0;
        const unsigned FrameCount = GPortDrawsCounted;
        VitaLog("VitaGfx: in the last 10 s, per frame: %.0f KB of vertices copied to vitaGL, %.0f program binds",
            GPortVertexBytes / 1024.0 / (FrameCount - FramesAtLine > 0 ? FrameCount - FramesAtLine : 1), GPortProgramBinds / static_cast<double>(FrameCount - FramesAtLine > 0 ? FrameCount - FramesAtLine : 1));
        GPortVertexBytes = 0;
        GPortProgramBinds = 0;
        const unsigned LineFrames = FrameCount - FramesAtLine > 0 ? FrameCount - FramesAtLine : 1;
        FramesAtLine = FrameCount;
        VitaLog("VitaGfx: vitaGL frees per present peak %d (since boot %d)", GPurgePeak, GPurgePeakAll);
        {
            static unsigned LastModes[4] = {};
            unsigned Now[4];
            for (int m = 0; m < 4; m++)
            {
                Now[m] = vgl_depth_mode_scenes[m] - LastModes[m];
                LastModes[m] = vgl_depth_mode_scenes[m];
            }
            const unsigned Frames = LineFrames;
            VitaLog("VitaGfx: scenes per frame by depth and stencil kept: %.1f neither, %.1f loaded only, %.1f stored only, %.1f both",
                Now[0] / static_cast<double>(Frames), Now[1] / static_cast<double>(Frames), Now[2] / static_cast<double>(Frames),
                Now[3] / static_cast<double>(Frames));
        }
        GPurgePeak = 0;
    }
    // any change makes new target storage (cdram) and gxm render target memory (user ram) before the old is freed; with
    // little of either left the scale stays. vitaGL's ram pool is not used for either.
    if (Wanted != GAppliedScale)
    {
        sceKernelGetFreeMemorySize(&FreeInfo);
        if (vglMemFree(VGL_MEM_VRAM) < 16u * 1024 * 1024 || FreeInfo.size_user < 4u * 1024 * 1024)
        {
            static unsigned long long NextNote = 0;
            if (FrameStart > NextNote)
            {
                NextNote = FrameStart + 30000000ull;
                VitaLog("VitaGfx: dynamic scale stays %.4f, cdram free %u KB, user ram free %u KB", GAppliedScale,
                    static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024), static_cast<unsigned>(FreeInfo.size_user / 1024));
            }
            GWantedScale = Wanted = GAppliedScale;
        }
    }
    if (Wanted != GAppliedScale && !GFixedScale)
    {
        const float Old = GAppliedScale;
        GAppliedScale = Wanted;
        for (FTarget* T : GScreenTargets)
            MakeTargetStorage(T, T->Width, T->Height);
        VitaLog("VitaGfx: dynamic scale %.4f -> %.4f (%dx%d), %d screen targets restored, cdram free %u KB", Old, Wanted,
            static_cast<int>(ScreenWidth * Wanted + 0.5f), static_cast<int>(ScreenHeight * Wanted + 0.5f), static_cast<int>(GScreenTargets.size()),
            static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024));
    }
}

void port::gfx::vgl::BeginFrame(int depthMode)
{
    // a new back buffer: no clear from the last frame counts
    GDrawSerial++;
    if (GTracing && GCurrentTarget)
    {
        EndTimedScene();
        GTraceLine += ", screen";
    }
    GCurrentTarget = nullptr;
    GScreenDrawn = false;
    BindFramebuffer(0);
    ApplyDepthModeAfterBind(depthMode);
    SetViewport(0, 0, ScreenWidth, ScreenHeight);
}

void port::gfx::vgl::SetViewport(int x, int y, int width, int height)
{
    GViewportX = x;
    GViewportY = y;
    GViewportW = width;
    GViewportH = height;
}

namespace {

void GlClear(const FPendingClear& C)
{
    // a d3d clear stays inside the viewport
    glEnable(GL_SCISSOR_TEST);
    int X, Y, W, H;
    StoredSpan(C.X, C.W, X, W);
    StoredSpan(C.Y, C.H, Y, H);
    glScissor(X, GlY(Y, H), W, H);
    if (C.Bits & GL_COLOR_BUFFER_BIT)
    {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(C.R, C.G, C.B, C.A);
    }
    if (C.Bits & GL_DEPTH_BUFFER_BIT)
    {
        glDepthMask(GL_TRUE);
        glClearDepthf(C.Z);
    }
    if (C.Bits & GL_STENCIL_BUFFER_BIT)
    {
        glStencilMask(0xff);
        glClearStencil(C.Stencil);
    }
    glClear(C.Bits);
    glDisable(GL_SCISSOR_TEST);
}

// the held screen clears, before the first draw of a screen scene
void FlushScreenClears()
{
    if (GCurrentTarget)
        return;
    GScreenDrawn = true;
    for (const FPendingClear& C : GScreenClears)
        GlClear(C);
    GScreenClears.clear();
}

}

void port::gfx::vgl::Clear(bool color, float r, float g, float b, float a, bool depth, float z, bool stencil, unsigned stencilValue)
{
    if (!color && !depth && !stencil)
        return;
    FPendingClear C;
    C.Bits = (color ? GL_COLOR_BUFFER_BIT : 0) | (depth ? GL_DEPTH_BUFFER_BIT : 0) | (stencil ? GL_STENCIL_BUFFER_BIT : 0);
    C.R = r;
    C.G = g;
    C.B = b;
    C.A = a;
    C.Z = z;
    C.Stencil = stencilValue & 0xff;
    C.X = GViewportX;
    C.Y = GViewportY;
    C.W = GViewportW;
    C.H = GViewportH;
    // the same target and rect, nothing drawn anywhere since, and every buffer this clears was cleared to the same value
    static FPendingClear Last;
    static const void* LastTarget = nullptr;
    static unsigned LastSerial = ~0u;
    const bool bRepeat = LastSerial == GDrawSerial && LastTarget == GCurrentTarget && Last.X == C.X && Last.Y == C.Y && Last.W == C.W
        && Last.H == C.H && (C.Bits & ~Last.Bits) == 0
        && (!color || (Last.R == r && Last.G == g && Last.B == b && Last.A == a)) && (!depth || Last.Z == z)
        && (!stencil || Last.Stencil == C.Stencil);
    if (bRepeat)
        return;
    Last = C;
    LastTarget = GCurrentTarget;
    LastSerial = GDrawSerial;
    if (stencil && !GCurrentTarget)
        GWindowStencil = stencilValue & 0xff;
    if (!GCurrentTarget && !GScreenDrawn)
        GScreenClears.push_back(C);
    else
        GlClear(C);
    if (GTracing)
        GTraceLine += std::string(" clear ") + (color ? "c" : "") + (depth ? "z" : "") + (stencil ? "s" : "");
}

void* port::gfx::vgl::NewTexture(Format format, int mips, bool cube)
{
    FTexture* T = new FTexture;
    T->Target = cube ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
    T->Fmt = format;
    T->Mips = cube ? 1 : mips;
    return T;
}

void port::gfx::vgl::InitTexture(void* texture)
{
    InitTextureObject(static_cast<FTexture*>(texture));
}

size_t port::gfx::vgl::UploadBytes(void* texture, int width, int height, int bytesPerRow)
{
    const FTexture* T = static_cast<const FTexture*>(texture);
    if (Compressed(T->Fmt))
        return static_cast<size_t>(bytesPerRow) * ((height + 3) / 4);
    if (height <= 0)
        return 0;
    const int Row = width * (T->Fmt == Format::V8U8 ? 2 : 4);
    return static_cast<size_t>(bytesPerRow) * (height - 1) + Row;
}

void port::gfx::vgl::UploadTexture(void* texture, int mip, int width, int height, const void* data, int bytesPerRow)
{
    FTexture* T = static_cast<FTexture*>(texture);
    glBindTexture(GL_TEXTURE_2D, T->Id);
    UploadLevel(T, GL_TEXTURE_2D, mip, width, height, data, bytesPerRow);
}

void port::gfx::vgl::DestroyTexture(void* texture)
{
    FTexture* T = static_cast<FTexture*>(texture);
    if (!T)
        return;
    glDeleteTextures(1, &T->Id);
    delete T;
}

namespace {
FHwProgram* BuildHwProgram(const char* vertexText, const char* pixelText, const char* macros, unsigned cubeStages, unsigned colorInputs, bool bAlphaTest)
{
    std::string VertexSource, FragmentSource;
    unsigned Inputs = 0;
    const unsigned long long Start = sceKernelGetProcessTimeWide();
    if (!TranslateHardwareShaderGlsl(vertexText, pixelText, macros, cubeStages, colorInputs, bAlphaTest, VertexSource, FragmentSource, Inputs))
    {
        VitaLog("VitaGfx: hardware shader not translated, drawn with the stand-in");
        return nullptr;
    }
    const FShaderPair Shaders(VertexSource, FragmentSource);
    if (!Compiled(Shaders.Vertex) || !Compiled(Shaders.Fragment))
    {
        glDeleteShader(Shaders.Vertex);
        glDeleteShader(Shaders.Fragment);
        return nullptr;
    }
    FHwProgram* P = new FHwProgram;
    P->Inputs = Inputs;
    // the translator writes every vertex constant as c[N] with a literal N (no relative addressing)
    P->ConstCount = 0;
    for (size_t At = VertexSource.find("c["); At != std::string::npos; At = VertexSource.find("c[", At + 2))
    {
        if (At > 0 && (isalnum(static_cast<unsigned char>(VertexSource[At - 1])) || VertexSource[At - 1] == '_'))
            continue;
        const int Index = atoi(VertexSource.c_str() + At + 2);
        if (Index >= 0 && Index < 96 && VertexSource.compare(At, 6, "c[96];") != 0)
            P->ConstCount = std::max(P->ConstCount, Index + 1);
    }
    P->Id = glCreateProgram();
    glAttachShader(P->Id, Shaders.Vertex);
    glAttachShader(P->Id, Shaders.Fragment);
    for (GLuint i = 0; i < 16; i++)
    {
        if (Inputs & (1u << i))
            glBindAttribLocation(P->Id, i, ("a_i" + std::to_string(i)).c_str());
    }
    glLinkProgram(P->Id);
    Shaders.Keep();
    VitaLogCompile(sceKernelGetProcessTimeWide() - Start);
    VitaLog("VitaGfx: hardware shader program ready in %llu ms", (sceKernelGetProcessTimeWide() - Start) / 1000);
    GLint Ok = 0;
    glGetProgramiv(P->Id, GL_LINK_STATUS, &Ok);
    if (!Ok)
    {
        VitaLog("ERROR: VitaGfx: hardware shader link failed");
        glDeleteProgram(P->Id);
        delete P;
        return nullptr;
    }
    glUseProgram(P->Id);
    for (int i = 0; i < 4; i++)
    {
        const GLint Location = glGetUniformLocation(P->Id, ("s" + std::to_string(i)).c_str());
        if (Location >= 0)
            glUniform1i(Location, i);
    }
    P->C = glGetUniformLocation(P->Id, "c");
    P->Half = glGetUniformLocation(P->Id, "u_half");
    P->PixelC = glGetUniformLocation(P->Id, "u_c");
    P->TexScale = glGetUniformLocation(P->Id, "u_ts");
    P->VertexTexScale = glGetUniformLocation(P->Id, "u_vts");
    P->Signed = glGetUniformLocation(P->Id, "u_sg");
    P->Bump = glGetUniformLocation(P->Id, "u_bump");
    P->AlphaRef = glGetUniformLocation(P->Id, "u_aref");
    return P;
}
}

void* port::gfx::vgl::CreateHwProgram(const char* vertexText, const char* pixelText, const char* macros, unsigned cubeStages, unsigned colorInputs)
{
    FHwProgram* P = BuildHwProgram(vertexText, pixelText, macros, cubeStages, colorInputs, false);
    if (P)
    {
        P->VertexText = vertexText;
        P->PixelText = pixelText;
        P->Macros = macros ? macros : "";
        P->CubeStages = cubeStages;
        P->ColorInputs = colorInputs;
    }
    return P;
}

namespace {
// the input rows a program reads: up to its highest input register
int HwStride(const FHwProgram* P, int Given)
{
    int Stride = Given;
    for (int i = Given; i < 16; i++)
    {
        if (P->Inputs & (1u << i))
            Stride = i + 1;
    }
    return Stride;
}
}

int port::gfx::vgl::HwRowWidth(void* program, int given)
{
    return HwStride(static_cast<const FHwProgram*>(program), given);
}

int port::gfx::vgl::HwConstCount(void* program)
{
    return program ? static_cast<const FHwProgram*>(program)->ConstCount : 96;
}

int port::gfx::vgl::HwProgramInputCount(void* program)
{
    return program ? HwStride(static_cast<const FHwProgram*>(program), 0) : 0;
}

namespace {
// a hardware shader draw's program, blending, depth, constants and textures
const FHwProgram* ApplyHwState(const HwDrawState& state)
{
    FHwProgram* Base = static_cast<FHwProgram*>(state.Program);
    const FHwProgram* P = Base;
    if (state.Base.AlphaRef >= 0.f)
    {
        if (!Base->AlphaTested)
            Base->AlphaTested = BuildHwProgram(Base->VertexText.c_str(), Base->PixelText.c_str(), Base->Macros.c_str(), Base->CubeStages, Base->ColorInputs, true);
        if (Base->AlphaTested)
            P = Base->AlphaTested;
    }
    glUseProgram(P->Id);
    GPortProgramBinds++;
    if (state.BlendEnable)
    {
        glEnable(GL_BLEND);
        glBlendFunc(HwBlendFactor(state.SrcBlend), HwBlendFactor(state.DestBlend));
    }
    else
        glDisable(GL_BLEND);
    ApplyDepthStencil(state.Base);
    ApplyRaster(state.Base.Cull);

    if (P->C >= 0 && P->ConstCount > 0)
        glUniform4fv(P->C, P->ConstCount, state.VertexConstants);
    const float ViewScale = GCurrentTarget ? GCurrentTarget->Scale : 1.f;
    const float Half[4] = {1.f / (GViewportW * ViewScale), 1.f / (GViewportH * ViewScale), GCurrentTarget ? -1.f : 1.f, 0.f};
    glUniform4fv(P->Half, 1, Half);
    if (P->PixelC >= 0)
        glUniform4fv(P->PixelC, 8, state.PixelConstants);
    if (P->Bump >= 0)
        glUniform4fv(P->Bump, 1, state.BumpScale);
    if (P->AlphaRef >= 0)
        glUniform1f(P->AlphaRef, state.Base.AlphaRef);

    float TexScale[16], Signed[16];
    for (int i = 0; i < 4; i++)
    {
        const bool Cube = (state.CubeStages & (1u << i)) != 0;
        FTexture* T = static_cast<FTexture*>(state.Textures[i]);
        // a texture of the other kind would bind to the unit's other slot and leave the sampler reading whatever was
        // last bound there, freed textures included
        if (T && (T->Target == GL_TEXTURE_CUBE_MAP) != Cube)
            T = nullptr;
        if (!T)
            T = EmptyTexture(Cube);
        BindTexture(i, T, state.ClampU[i], state.ClampV[i]);
        const bool Linear = state.Linear[i] && T->Width > 0 && T->Height > 0;
        TexScale[i * 4 + 0] = Linear ? 1.f / static_cast<float>(T->Width) : 1.f;
        TexScale[i * 4 + 1] = Linear ? 1.f / static_cast<float>(T->Height) : 1.f;
        TexScale[i * 4 + 2] = TexScale[i * 4 + 3] = 1.f;
        // v8u8 reads as (u, v, 0, 1) and the four-channel signed format decodes every channel
        const float Uv = T->Fmt == Format::V8U8 || T->Fmt == Format::RGBA8Snorm ? 1.f : 0.f;
        Signed[i * 4 + 0] = Signed[i * 4 + 1] = Signed[i * 4 + 2] = Uv;
        Signed[i * 4 + 3] = T->Fmt == Format::RGBA8Snorm ? 1.f : 0.f;
    }
    if (P->TexScale >= 0)
        glUniform4fv(P->TexScale, 4, TexScale);
    if (P->VertexTexScale >= 0)
        glUniform4fv(P->VertexTexScale, 4, TexScale);
    if (P->Signed >= 0)
        glUniform4fv(P->Signed, 4, Signed);

    return P;
}

// rows of one constant for input registers no stream feeds, grown to the largest draw
struct FConstRows
{
    GLuint Id = 0;
    int Rows = 0;
};
FConstRows GZeroRows, GOneRows;

GLuint ConstRows(FConstRows& R, int Rows, float W)
{
    if (R.Rows < Rows)
    {
        const int Count = std::max(std::max(Rows, R.Rows * 2), 1024);
        std::vector<float> Data(static_cast<size_t>(Count) * 4, 0.f);
        for (int i = 0; i < Count; i++)
            Data[i * 4 + 3] = W;
        if (!R.Id)
            glGenBuffers(1, &R.Id);
        glBindBuffer(GL_ARRAY_BUFFER, R.Id);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(Count) * 16, Data.data(), GL_STATIC_DRAW);
        R.Rows = Count;
    }
    return R.Id;
}

// a draw's 32 bit list as 16 bit, or the kept 16 bit copy
void DrawHwIndices(Prim prim, int vertexCount, const uint32_t* indices, int indexCount, void* keptIndices16)
{
    if (keptIndices16)
    {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, static_cast<FBuffer*>(keptIndices16)->Id);
        glDrawElements(PrimMode(prim), indexCount, GL_UNSIGNED_SHORT, nullptr);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    }
    else if (indices && vertexCount <= 0xffff)
    {
        // the lists are rebased to their own vertices, so they fit 16 bit
        static std::vector<uint16_t> Narrow;
        Narrow.resize(indexCount);
        for (int i = 0; i < indexCount; i++)
            Narrow[i] = static_cast<uint16_t>(indices[i]);
        glDrawElements(PrimMode(prim), indexCount, GL_UNSIGNED_SHORT, Narrow.data());
    }
    else if (indices)
        glDrawElements(PrimMode(prim), indexCount, GL_UNSIGNED_INT, indices);
    else
        glDrawArrays(PrimMode(prim), 0, vertexCount);
}
}

void port::gfx::vgl::DrawHw(const HwDrawState& state, Prim prim, const float* inputs, int vertexCount, int inputsPerVertex, const uint32_t* indices, int indexCount,
    void* keptInputs, void* keptIndices16)
{
    if (!GOpen || vertexCount <= 0 || !state.Program)
        return;
    GSceneDraws++;
    GDrawSerial++;
    FTimedScreenDraw Timed{"hw", vertexCount};
    if (!GCurrentTarget && !GScreenDrawn)
        FlushScreenClears();
    const FHwProgram* P = ApplyHwState(state);
    if (GTracing && P)
        TraceHwDraw(P->PixelText, vertexCount, state.BlendEnable ? state.SrcBlend * 10 + state.DestBlend : 0);

    // inputs the vertex program reads past the ones given read zero, as the metal backend's do. vitaGL takes every
    // attribute as an offset into one interleaved stream, so those registers are padded into the vertices; rows built
    // as wide as HwProgramInputCount need none.
    const int Stride = HwStride(P, inputsPerVertex);
    const float* Vertices = inputs;
    static std::vector<float> Padded;
    if (Stride > inputsPerVertex)
    {
        Padded.assign(static_cast<size_t>(vertexCount) * Stride * 4, 0.f);
        for (int v = 0; v < vertexCount; v++)
            memcpy(&Padded[static_cast<size_t>(v) * Stride * 4], inputs + static_cast<size_t>(v) * inputsPerVertex * 4, inputsPerVertex * 16);
        Vertices = Padded.data();
    }
    // a kept copy is drawn in place; otherwise one copy into a buffer (client arrays made vitaGL scan the indices and
    // copy the vertices and indices again)
    GLuint VertexBuffer;
    if (keptInputs && Stride == inputsPerVertex)
        VertexBuffer = static_cast<FBuffer*>(keptInputs)->Id;
    else
    {
        VertexBuffer = TransientBuffer();
        glBindBuffer(GL_ARRAY_BUFFER, VertexBuffer);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertexCount) * Stride * 16, Vertices, GL_STREAM_DRAW);
        GPortVertexBytes += static_cast<unsigned long long>(vertexCount) * Stride * 16;
    }
    glBindBuffer(GL_ARRAY_BUFFER, VertexBuffer);
    for (GLuint i = 0; i < 16; i++)
    {
        if (!(P->Inputs & (1u << i)))
            continue;
        if (i >= AttribCount)
            glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, Stride * 16, reinterpret_cast<const void*>(static_cast<intptr_t>(i * 16)));
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    DrawHwIndices(prim, vertexCount, indices, indexCount, keptIndices16);
    // the fixed function programs use the first arrays only
    for (GLuint i = AttribCount; i < 16; i++)
    {
        if (P->Inputs & (1u << i))
            glDisableVertexAttribArray(i);
    }
}

void port::gfx::vgl::DrawHwStreams(const HwDrawState& state, Prim prim, const Stream* streams, int numStreams, const HwInput* inputs, int numInputs,
    int firstVertex, int vertexCount, const uint32_t* indices, int indexCount, void* keptIndices16)
{
    if (!GOpen || vertexCount <= 0 || !state.Program)
        return;
    GSceneDraws++;
    GDrawSerial++;
    FTimedScreenDraw Timed{"hw", vertexCount};
    if (!GCurrentTarget && !GScreenDrawn)
        FlushScreenClears();
    const FHwProgram* P = ApplyHwState(state);
    if (GTracing && P)
        TraceHwDraw(P->PixelText, vertexCount, state.BlendEnable ? state.SrcBlend * 10 + state.DestBlend : 0);
    // colours come straight from the stream in d3d's byte order
    const float ViewScale = GCurrentTarget ? GCurrentTarget->Scale : 1.f;
    const float Half[4] = {1.f / (GViewportW * ViewScale), 1.f / (GViewportH * ViewScale), GCurrentTarget ? -1.f : 1.f, 1.f};
    glUniform4fv(P->Half, 1, Half);
    // each stream is its kept buffer, from the first vertex, or this draw's vertices copied once
    GLuint Buffers[MaxStreams] = {};
    GLintptr Bases[MaxStreams] = {};
    for (int i = 0; i < numStreams && i < MaxStreams; i++)
    {
        const Stream& From = streams[i];
        if (From.Buffer)
        {
            Buffers[i] = static_cast<FBuffer*>(From.Buffer)->Id;
            Bases[i] = static_cast<GLintptr>(firstVertex) * From.Stride;
        }
        else if (From.Data && From.Stride > 0)
        {
            Buffers[i] = TransientBuffer();
            glBindBuffer(GL_ARRAY_BUFFER, Buffers[i]);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertexCount) * From.Stride,
                static_cast<const uint8_t*>(From.Data) + static_cast<size_t>(firstVertex) * From.Stride, GL_STREAM_DRAW);
            GPortVertexBytes += static_cast<unsigned long long>(vertexCount) * From.Stride;
        }
    }
    for (GLuint i = 0; i < 16; i++)
    {
        if (!(P->Inputs & (1u << i)))
            continue;
        if (i >= AttribCount)
            glEnableVertexAttribArray(i);
        const HwInput* In = static_cast<int>(i) < numInputs ? &inputs[i] : nullptr;
        if (In && In->Components > 0 && In->Stream < numStreams && Buffers[In->Stream])
        {
            glBindBuffer(GL_ARRAY_BUFFER, Buffers[In->Stream]);
            const void* Offset = reinterpret_cast<const void*>(Bases[In->Stream] + In->Offset);
            if (In->Bytes)
                glVertexAttribPointer(i, 4, GL_UNSIGNED_BYTE, GL_TRUE, streams[In->Stream].Stride, Offset);
            else
                glVertexAttribPointer(i, In->Components, GL_FLOAT, GL_FALSE, streams[In->Stream].Stride, Offset);
        }
        else
        {
            // no stream: (0, 0, 0, 1) for a mapped register without a source, zero for the program's padding
            const bool One = In && In->Constant[3] != 0.f;
            glBindBuffer(GL_ARRAY_BUFFER, ConstRows(One ? GOneRows : GZeroRows, vertexCount, One ? 1.f : 0.f));
            glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, 16, nullptr);
        }
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    DrawHwIndices(prim, vertexCount, indices, indexCount, keptIndices16);
    for (GLuint i = AttribCount; i < 16; i++)
    {
        if (P->Inputs & (1u << i))
            glDisableVertexAttribArray(i);
    }
}

void* port::gfx::vgl::NewBuffer(int bytes)
{
    FBuffer* B = new FBuffer;
    B->Bytes = bytes;
    return B;
}

void port::gfx::vgl::InitBuffer(void* buffer, const void* data)
{
    FBuffer* B = static_cast<FBuffer*>(buffer);
    glGenBuffers(1, &B->Id);
    glBindBuffer(GL_ARRAY_BUFFER, B->Id);
    glBufferData(GL_ARRAY_BUFFER, B->Bytes, data, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

int port::gfx::vgl::BufferBytes(void* buffer)
{
    return static_cast<FBuffer*>(buffer)->Bytes;
}

bool port::gfx::vgl::TakeNarrowCheck(void* buffer)
{
    FBuffer* B = static_cast<FBuffer*>(buffer);
    if (B->NarrowChecked)
        return false;
    B->NarrowChecked = true;
    return true;
}

void port::gfx::vgl::InitNarrow(void* buffer, const uint16_t* indices, int count)
{
    FBuffer* B = static_cast<FBuffer*>(buffer);
    glGenBuffers(1, &B->Narrow);
    glBindBuffer(GL_ARRAY_BUFFER, B->Narrow);
    glBufferData(GL_ARRAY_BUFFER, count * 2, indices, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void port::gfx::vgl::DestroyBuffer(void* buffer)
{
    FBuffer* B = static_cast<FBuffer*>(buffer);
    if (!B)
        return;
    glDeleteBuffers(1, &B->Id);
    if (B->Narrow)
        glDeleteBuffers(1, &B->Narrow);
    delete B;
}

void port::gfx::vgl::UploadCubeFace(void* texture, int face, int size, const void* data, int bytesPerRow)
{
    FTexture* T = static_cast<FTexture*>(texture);
    glBindTexture(GL_TEXTURE_CUBE_MAP, T->Id);
    UploadLevel(T, GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, size, size, data, bytesPerRow);
}

void* port::gfx::vgl::NewRenderTarget()
{
    return new FTarget;
}

void port::gfx::vgl::InitRenderTarget(void* target, int width, int height)
{
    FTarget* T = static_cast<FTarget*>(target);
    glGenTextures(1, &T->Color.Id);
    glBindTexture(GL_TEXTURE_2D, T->Color.Id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glGenRenderbuffers(1, &T->Depth);
    glGenFramebuffers(1, &T->Framebuffer);
    GTargetCount++;
    MakeTargetStorage(T, width, height);
}

void port::gfx::vgl::ResizeRenderTarget(void* target, int width, int height)
{
    MakeTargetStorage(static_cast<FTarget*>(target), width, height);
}

void port::gfx::vgl::DestroyRenderTarget(void* target)
{
    FTarget* T = static_cast<FTarget*>(target);
    if (T == GCurrentTarget)
    {
        GCurrentTarget = nullptr;
        BindFramebuffer(0);
    }
    const auto Listed = std::find(GScreenTargets.begin(), GScreenTargets.end(), T);
    if (Listed != GScreenTargets.end())
        GScreenTargets.erase(Listed);
    // vitaGL frees the gxm render target once the gpu is done with it
    glDeleteFramebuffers(1, &T->Framebuffer);
    glDeleteRenderbuffers(1, &T->Depth);
    glDeleteTextures(1, &T->Color.Id);
    GTargetCount--;
    VitaLog("VitaGfx: render target %dx%d freed, %d targets alive", T->Width, T->Height, GTargetCount);
    delete T;
}

void ApplyDepthModeAfterBind(int depthMode)
{
    if (depthMode >= 0)
        vglSetNextSceneDepthMode((depthMode & 1) ? GL_TRUE : GL_FALSE, (depthMode & 2) ? GL_TRUE : GL_FALSE);
}

namespace {

void ApplyDepthMode(int depthMode) { ApplyDepthModeAfterBind(depthMode); }

}

bool port::gfx::vgl::TargetSize(void* target, int& width, int& height)
{
    const FTarget* T = static_cast<const FTarget*>(target);
    width = T ? T->Width : ScreenWidth;
    height = T ? T->Height : ScreenHeight;
    return width > 0 && height > 0;
}

bool port::gfx::vgl::DepthModesAllowed()
{
    static const bool bKeep = [] { FILE* F = fopen("ux0:data/deltasquad/depthkeep", "rb"); if (F) fclose(F); return F != nullptr; }();
    return !bKeep && !GTracing;
}

void port::gfx::vgl::SetRenderTarget(void* target, int depthMode)
{
    FTarget* T = static_cast<FTarget*>(target);
    if (T != GCurrentTarget)
        GDrawSerial++;
    if (T == GCurrentTarget)
        return;
    GCurrentTarget = T;
    VitaLogTargetSwitch(T == nullptr);
    if (!T)
        GScreenDrawn = false;
    if (GTracing)
    {
        EndTimedScene();
        char Part[64];
        if (T)
            snprintf(Part, sizeof(Part), ", %dx%d", T->Width, T->Height);
        GTraceLine += T ? Part : ", screen";
    }
    BindFramebuffer(T ? T->Framebuffer : 0);
    ApplyDepthMode(depthMode);
    SetViewport(0, 0, TargetWidth(), TargetHeight());
    if (T && T->Width == ScreenWidth && T->Height == ScreenHeight)
        Clear(false, 0.f, 0.f, 0.f, 0.f, false, 1.f, true, GWindowStencil);
}

void* port::gfx::vgl::RenderTargetColor(void* target)
{
    return target ? &static_cast<FTarget*>(target)->Color : nullptr;
}

void port::gfx::vgl::Draw(const DrawState& state, const Geometry& geometry)
{
    // the stages below each switch to their own profiler zone
    PortZoneEnter(PZ_GlProgram);
    struct FLeaveZone
    {
        ~FLeaveZone() { PortZoneLeave(); }
    } LeaveZone;
    const auto Stage = [](EPortZone Next) {
        PortZoneLeave();
        PortZoneEnter(Next);
    };
    const int Count = geometry.IndexData ? geometry.IndexCount : geometry.VertexCount;
    if (!GOpen || Count <= 0)
        return;
    GSceneDraws++;
    GDrawSerial++;
    FTimedScreenDraw Timed{"fixed", Count};
    if (GTracing && (GSceneDraws <= 3 || GTraceDraws))
    {
        int Textures = 0;
        for (void* T : {state.Texture, state.Lightmap, state.Texture2, state.MaskTexture, state.Emissive, state.EmissiveMask, state.Cube,
                 state.CubeMask, state.EnvTexture, state.Gradient, state.Detail, state.Opacity, state.DiffuseEnv, state.Bump, state.SpecEnv, state.SpecMask})
            Textures += T != nullptr;
        char Part[48];
        snprintf(Part, sizeof(Part), "fixed %d tex %dv b%d%s%s", Textures, Count, static_cast<int>(state.BlendMode),
            state.Work.NumLights ? " lit" : "", state.Fog ? " fog" : "");
        GLastDrawWhat = Part;
        if (GSceneDraws <= 3)
            GSceneWhat += (GSceneWhat.empty() ? "" : "; ") + GLastDrawWhat;
    }
    if (!GCurrentTarget && !GScreenDrawn)
        FlushScreenClears();
    const FVertexFeatures F = VertexFeatures(state, geometry);
    FProgram& P = ProgramFor(state, F);
    // the first draws of each program with each kind of texture, so a log from hardware shows which draws go missing
    {
        static std::unordered_map<uint64_t, bool> Seen;
        const FTexture* Base = static_cast<const FTexture*>(state.Texture);
        const uint64_t Kind = static_cast<uint64_t>(P.Id) << 40 | static_cast<uint64_t>(state.BlendMode) << 36
            | (Base ? static_cast<uint64_t>(Base->Fmt) << 32 | static_cast<uint64_t>(Base->Width) << 16 | Base->Height : 0xffffffffull);
        if (Seen.size() < 100 && Seen.emplace(Kind, true).second)
            VitaLog("VitaGfx: program %u draws texture format %d %dx%d, blend %d", P.Id, Base ? static_cast<int>(Base->Fmt) : -1,
                Base ? Base->Width : 0, Base ? Base->Height : 0, static_cast<int>(state.BlendMode));
        // the full state of the first blended draws, and where their first vertex lands
        static int Detailed = 0;
        if (state.BlendMode != Blend::Opaque && Detailed < 16 && !GInSelfTest)
        {
            Detailed++;
            VitaLog("draw %d: target %s %dx%d viewport %d,%d %dx%d, blend %d, depth test %d write %d, cull %d, zbias %d, "
                    "stencil test %d ref %u mask %02x write %02x ops %d/%d/%d, alpharef %.3f, tint %.2f %.2f %.2f %.2f, colour source %d",
                Detailed, GCurrentTarget ? "texture" : "window", TargetWidth(), TargetHeight(), GViewportX, GViewportY, GViewportW, GViewportH,
                static_cast<int>(state.BlendMode), state.DepthTest, state.DepthWrite, state.Cull, state.ZBias, state.StencilTest,
                state.StencilRef, state.StencilMask & 0xff, state.StencilWriteMask & 0xff, state.StencilFail, state.StencilZFail,
                state.StencilPass, state.AlphaRef, state.Tint[0], state.Tint[1], state.Tint[2], state.Tint[3], state.Work.ColorSource);
            const AttribSource& Pos = geometry.Attribs[AttribPosition];
            const AttribSource& Col = geometry.Attribs[AttribDiffuse];
            const Stream& PosStream = geometry.Streams[Pos.Stream];
            int First = geometry.FirstVertex;
            if (geometry.IndexData && (!geometry.IndexBuffer || geometry.BaseVertex))
            {
                uint32_t Index = 0;
                memcpy(&Index, static_cast<const uint8_t*>(geometry.IndexData), geometry.IndexSize);
                First = static_cast<int>(Index) + geometry.BaseVertex;
            }
            VitaLog("draw %d: prim %d, %d streams, position stream %d stride %d %s, colour type %d stream %d offset %d, index size %d count %d "
                    "first %d base %d %s, vertices %d from %d",
                Detailed, static_cast<int>(geometry.Primitive), geometry.NumStreams, Pos.Stream, PosStream.Stride,
                PosStream.Buffer ? "kept buffer" : "copied", static_cast<int>(Col.Type), Col.Stream, Col.Offset, geometry.IndexSize,
                geometry.IndexCount, geometry.FirstIndex, geometry.BaseVertex, geometry.IndexBuffer ? "kept indices" : "copied indices",
                geometry.VertexCount, geometry.FirstVertex);
            if (!PosStream.Buffer && PosStream.Data && Pos.Type == AttribType::Float3)
            {
                float V[3];
                memcpy(V, static_cast<const uint8_t*>(PosStream.Data) + First * PosStream.Stride + Pos.Offset, sizeof(V));
                float Clip[4];
                for (int c = 0; c < 4; c++)
                    Clip[c] = V[0] * state.Matrix[c] + V[1] * state.Matrix[4 + c] + V[2] * state.Matrix[8 + c] + state.Matrix[12 + c];
                uint32_t Color = 0;
                const Stream& ColStream = geometry.Streams[Col.Stream];
                if (Col.Type == AttribType::Color && !ColStream.Buffer && ColStream.Data)
                    memcpy(&Color, static_cast<const uint8_t*>(ColStream.Data) + First * ColStream.Stride + Col.Offset, 4);
                VitaLog("draw %d: first vertex %.1f %.1f %.3f, clip %.3f %.3f %.3f w %.3f, colour bytes %08x (argb)", Detailed, V[0], V[1], V[2],
                    Clip[0], Clip[1], Clip[2], Clip[3], Color);
            }
        }
    }
    Stage(PZ_GlState);
    glUseProgram(P.Id);
    GPortProgramBinds++;
    ApplyBlend(state.BlendMode);
    ApplyDepthStencil(state);
    ApplyRaster(state.Cull);
    Stage(PZ_GlUniforms);

    float Matrix[16];
    memcpy(Matrix, state.Matrix, sizeof(Matrix));
    const float ViewScale = GCurrentTarget ? GCurrentTarget->Scale : 1.f;
    // xbox pixel centres sit on whole coordinates and gl's on halves: move everything half a pixel right and down.
    // this is before the target flip, as in the hardware shader path.
    for (int Col = 0; Col < 4; Col++)
    {
        Matrix[Col * 4 + 0] += Matrix[Col * 4 + 3] / (GViewportW * ViewScale);
        Matrix[Col * 4 + 1] -= Matrix[Col * 4 + 3] / (GViewportH * ViewScale);
    }
    // the xbox z bias pulls decals and projectors toward the camera. gxm's depth bias did not stop shadows fighting
    // the floor on hardware, so the depth moves in the vertex program (DepthBiasScale), or without perspective here:
    // z - step * w, a fixed step in depth.
    // projectors on static meshes and terrain draw the mesh again with no bias, counting on the same depth as its
    // first pass; here that pass often went through a translated hardware shader, whose depth rounds differently
    // from this path's, so the shadow fought the surface. those get one step.
    const int ZBias = state.ZBias ? state.ZBias : (state.ProjectorFB >= 0 ? 1 : 0);
    float ZPull = 0.f;
    if (ZBias)
    {
        const bool bPerspective = state.Matrix[3] != 0.f || state.Matrix[7] != 0.f || state.Matrix[11] != 0.f;
        if (bPerspective)
            ZPull = DepthBiasScale() * static_cast<float>(ZBias);
        else
        {
            const float Step = FlatDepthBiasStep * static_cast<float>(ZBias);
            for (int Col = 0; Col < 4; Col++)
                Matrix[Col * 4 + 2] -= Step * Matrix[Col * 4 + 3];
        }
    }
    UploadUniform(P, 0, P.Matrix, Matrix, 16, true);
    UploadUniform(P, 1, P.Tint, state.Tint, 4);
    float Rows[80];
    SplitUV(state.UV, Rows + 0);
    SplitUV(state.UV2, Rows + 8);
    SplitUV(state.MaskUV, Rows + 16);
    SplitUV(state.EmissiveUV, Rows + 24);
    SplitUV(state.EmissiveMaskUV, Rows + 32);
    SplitUV(state.CubeMaskUV, Rows + 40);
    SplitUV(state.DetailUV, Rows + 48);
    SplitUV(state.OpacityUV, Rows + 56);
    SplitUV(state.BumpUV, Rows + 64);
    SplitUV(state.SpecMaskUV, Rows + 72);
    UploadUniform(P, 2, P.Rows, Rows, 80);
    const float Flip[4] = {GCurrentTarget ? -1.f : 1.f, ZPull, state.FogStart, state.FogEnd};
    UploadUniform(P, 3, P.Flip, Flip, 4);
    const float Params[20] = {
        state.AlphaRef, state.CombineScale, state.FogStart, state.FogEnd,
        state.FogColor[0], state.FogColor[1], state.FogColor[2], state.MaskConstant,
        state.BumpScale, state.LumaScale, state.LumaOffset, state.SpecBumpScale,
        state.SpecLumaScale, state.SpecLumaOffset, 0.f, 0.f,
        state.EmissiveColor[0], state.EmissiveColor[1], state.EmissiveColor[2], 0.f};
    UploadUniform(P, 4, P.Params, Params, 20);


    // the fixed function vertex work
    const VertexWork& W = state.Work;
    UploadUniform(P, 5, P.LocalToWorld, W.LocalToWorld, 16, true);
    UploadUniform(P, 6, P.LocalToCamera, W.LocalToCamera, 16, true);
    UploadUniform(P, 7, P.CameraToWorld, W.CameraToWorld, 16, true);
    {
        const float Eye[4] = {W.Eye[0], W.Eye[1], W.Eye[2], 0.f};
        UploadUniform(P, 8, P.Eye, Eye, 4);
        const float Ambient[4] = {W.Ambient[0], W.Ambient[1], W.Ambient[2], 0.f};
        UploadUniform(P, 9, P.Ambient, Ambient, 4);
    }
    UploadUniform(P, 10, P.GlobalColor, W.GlobalColor, 4);
    if (P.Lights >= 0 && F.Lights > 0)
    {
        // per light: position and type, direction and range, spot direction and cos theta, colour and cos phi, falloff
        float Lights[MaxLights * 20] = {};
        for (int i = 0; i < W.NumLights && i < F.Lights; i++)
        {
            const Light& L = W.Lights[i];
            float* Out = Lights + i * 20;
            const float Rows[20] = {L.Position[0], L.Position[1], L.Position[2], static_cast<float>(L.Type),
                L.Direction[0], L.Direction[1], L.Direction[2], L.Range,
                L.SpotDirection[0], L.SpotDirection[1], L.SpotDirection[2], L.CosTheta,
                L.Color[0], L.Color[1], L.Color[2], L.CosPhi,
                L.A0, L.A1, L.A2, 0.f};
            memcpy(Out, Rows, sizeof(Rows));
        }
        UploadUniform(P, 11, P.Lights, Lights, F.Lights * 20);
    }
    if (P.Terrain >= 0)
    {
        float Terrain[8];
        memcpy(Terrain, W.TerrainU, 16);
        memcpy(Terrain + 4, W.TerrainV, 16);
        UploadUniform(P, 12, P.Terrain, Terrain, 8);
    }
    if (P.Proj >= 0)
    {
        float Proj[24] = {};
        memcpy(Proj + 0, W.ProjS, 16);
        memcpy(Proj + 4, W.ProjT, 16);
        memcpy(Proj + 8, W.ProjQ, 16);
        memcpy(Proj + 12, W.GradS, 16);
        memcpy(Proj + 16, W.GradT, 16);
        memcpy(Proj + 20, W.ProjectorAxis, 12);
        UploadUniform(P, 13, P.Proj, Proj, 24);
    }
    if (P.Gen >= 0)
    {
        // per generator: its flags, then its matrix's columns (identity without one)
        float Gen[64] = {};
        const EnvGen* Gens[4] = {&W.CubeGen, &W.DiffuseGen, &W.SpecGen, &W.CoordsGen};
        for (int g = 0; g < 4; g++)
        {
            float* Out = Gen + g * 16;
            Out[0] = Gens[g]->Normal ? 1.f : 0.f;
            Out[1] = Gens[g]->World ? 1.f : 0.f;
            Out[2] = Gens[g]->Sphere ? 1.f : 0.f;
            for (int Col = 0; Col < 3; Col++)
                for (int Row = 0; Row < 3; Row++)
                    Out[4 + Col * 4 + Row] = Gens[g]->HasMatrix ? Gens[g]->Matrix[Row * 3 + Col] : (Row == Col ? 1.f : 0.f);
        }
        UploadUniform(P, 14, P.Gen, Gen, 64);
    }
    if (P.EnvUV >= 0)
    {
        const float EnvUV[8] = {W.EnvUV[0], W.EnvUV[1], W.EnvUV[2], W.EnvUV[3], W.EnvUV[4], W.EnvUV[5], 0.f, 0.f};
        UploadUniform(P, 15, P.EnvUV, EnvUV, 8);
    }

    Stage(PZ_GlTextures);
    // the same units the shader's samplers name; the clamped ones match the metal backend's samplers
    BindTexture(0, state.Texture, state.ClampU, state.ClampV);
    BindTexture(1, state.Lightmap, true, true);
    BindTexture(2, state.Texture2, false, false);
    BindTexture(3, state.MaskTexture, state.TerrainWeight != 0, state.TerrainWeight != 0);
    BindTexture(4, state.Emissive, false, false);
    BindTexture(5, state.EmissiveMask, false, false);
    BindTexture(6, state.Cube, true, true);
    BindTexture(7, state.CubeMask, false, false);
    BindTexture(8, state.Gradient, true, true);
    BindTexture(9, state.EnvTexture, false, false);
    BindTexture(10, state.Detail, false, false);
    BindTexture(11, state.Opacity, false, false);
    BindTexture(12, state.DiffuseEnv, true, true);
    BindTexture(13, state.Bump, false, false);
    BindTexture(14, state.SpecEnv, true, true);
    BindTexture(15, state.SpecMask, false, false);


    Stage(PZ_GlVertices);
    // each stream is a kept buffer or a refilled one; gl takes an attribute's offset into the buffer bound when it is set
    GLuint Streams[MaxStreams] = {};
    for (int i = 0; i < geometry.NumStreams; i++)
    {
        const Stream& From = geometry.Streams[i];
        if (From.Buffer)
            Streams[i] = static_cast<FBuffer*>(From.Buffer)->Id;
        else if (From.Data && From.Bytes > 0)
        {
            Streams[i] = TransientBuffer();
            glBindBuffer(GL_ARRAY_BUFFER, Streams[i]);
            glBufferData(GL_ARRAY_BUFFER, From.Bytes, From.Data, GL_STREAM_DRAW);
            GPortVertexBytes += From.Bytes;
        }
    }
    for (int a = 0; a < AttribCount; a++)
    {
        const AttribSource& From = geometry.Attribs[a];
        const GLint Location = P.Location[a];
        if (Location < 0 || From.Stream >= geometry.NumStreams || !Streams[From.Stream])
            continue;
        glBindBuffer(GL_ARRAY_BUFFER, Streams[From.Stream]);
        const GLsizei Stride = geometry.Streams[From.Stream].Stride;
        const void* Offset = reinterpret_cast<const void*>(static_cast<intptr_t>(From.Offset));
        switch (From.Type)
        {
        case AttribType::Float2: glVertexAttribPointer(Location, 2, GL_FLOAT, GL_FALSE, Stride, Offset); break;
        case AttribType::Float3: glVertexAttribPointer(Location, 3, GL_FLOAT, GL_FALSE, Stride, Offset); break;
        case AttribType::Color: glVertexAttribPointer(Location, 4, GL_UNSIGNED_BYTE, GL_TRUE, Stride, Offset); break;
        default: break;
        }
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    Stage(PZ_GlDraw);
    if (!geometry.IndexData)
    {
        glDrawArrays(PrimMode(geometry.Primitive), geometry.FirstVertex, Count);
        return;
    }
    // the gpu only gets 16 bit indices, as in the build where the menus worked on hardware; with 32 bit ones the
    // menus froze there. a kept 32 bit buffer gets a 16 bit twin once when it fits, other lists go as a 16 bit copy.
    if (geometry.IndexBuffer && !geometry.BaseVertex && geometry.IndexSize == 4)
    {
        const FBuffer* B = static_cast<const FBuffer*>(geometry.IndexBuffer);
        if (B->Narrow)
        {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, B->Narrow);
            glDrawElements(PrimMode(geometry.Primitive), Count, GL_UNSIGNED_SHORT,
                reinterpret_cast<const void*>(static_cast<intptr_t>(geometry.FirstIndex * 2)));
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
            return;
        }
    }
    // a kept buffer too large for a twin goes to the gpu as it is (test 5 sent those as 32 bit too)
    else if ((!geometry.IndexBuffer || geometry.BaseVertex) && (geometry.IndexSize == 4 || geometry.BaseVertex))
    {
        static std::vector<uint16_t> Narrow;
        Narrow.resize(Count);
        uint16_t* Out = Narrow.data();
        const uint32_t Base = geometry.BaseVertex;
        uint32_t Highest = 0;
        // the lists come from uint32_t and uint16_t vectors, so they are aligned
        if (geometry.IndexSize == 4)
        {
            const uint32_t* In = static_cast<const uint32_t*>(geometry.IndexData);
            for (int i = 0; i < Count; i++)
            {
                const uint32_t Value = In[i] + Base;
                Highest = Value > Highest ? Value : Highest;
                Out[i] = static_cast<uint16_t>(Value);
            }
        }
        else
        {
            const uint16_t* In = static_cast<const uint16_t*>(geometry.IndexData);
            for (int i = 0; i < Count; i++)
            {
                const uint32_t Value = In[i] + Base;
                Highest = Value > Highest ? Value : Highest;
                Out[i] = static_cast<uint16_t>(Value);
            }
        }
        if (Highest < 0xffff)
        {
            glDrawElements(PrimMode(geometry.Primitive), Count, GL_UNSIGNED_SHORT, Narrow.data());
            return;
        }
    }
    const GLenum IndexType = geometry.IndexSize == 4 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
    if (geometry.IndexSize == 4 || geometry.BaseVertex)
        VitaLogWideIndexDraw();
    if (geometry.IndexBuffer && !geometry.BaseVertex)
    {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, static_cast<FBuffer*>(geometry.IndexBuffer)->Id);
        glDrawElements(PrimMode(geometry.Primitive), Count, IndexType,
            reinterpret_cast<const void*>(static_cast<intptr_t>(geometry.FirstIndex * geometry.IndexSize)));
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        return;
    }
    if (!geometry.BaseVertex)
    {
        glDrawElements(PrimMode(geometry.Primitive), Count, IndexType, geometry.IndexData);
        return;
    }
    // vitaGL's base vertex draw is broken, so the base goes into a copy of the indices
    static std::vector<uint32_t> Based;
    Based.resize(Count);
    for (int i = 0; i < Count; i++)
    {
        uint32_t Value = 0;
        memcpy(&Value, static_cast<const uint8_t*>(geometry.IndexData) + i * geometry.IndexSize, geometry.IndexSize);
        Based[i] = Value + geometry.BaseVertex;
    }
    glDrawElements(PrimMode(geometry.Primitive), Count, GL_UNSIGNED_INT, Based.data());
}

void port::gfx::vgl::EndFrame(bool show)
{
    // clears still held land on the screen before it is shown
    if (!GScreenClears.empty())
    {
        if (GCurrentTarget)
        {
            GCurrentTarget = nullptr;
            BindFramebuffer(0);
        }
        FlushScreenClears();
    }
    if (GTracing)
    {
        EndTimedScene();
        VitaLog("%s; total record %.1f ms, gpu %.1f ms", GTraceLine.c_str(), GTraceCpu / 1000.0, GTraceGpu / 1000.0);
        GTracing = false;
        GNextTrace = sceKernelGetProcessTimeWide() + 10000000ull;
    }
    if (GOpen && show)
    {
        const unsigned long long SwapStart = sceKernelGetProcessTimeWide();
        GPurgePeak = std::max(GPurgePeak, frame_elem_purge_idx);
        GPurgePeakAll = std::max(GPurgePeakAll, frame_elem_purge_idx);
        if (frame_elem_purge_idx > 12000)
            VitaLog("WARNING: VitaGfx: %d objects freed in one present (vitaGL's list holds 16384)", frame_elem_purge_idx);
        {
            FPortZone Zone(PZ_Present);
            vglSwapBuffers(GL_FALSE);
        }
        VitaLogSwap(sceKernelGetProcessTimeWide() - SwapStart);
    }
}

namespace {

// the self test runs on the render thread inside Open, so it makes its objects directly
void* NewSelfTexture(Format F)
{
    void* T = vgl::NewTexture(F, 1, false);
    vgl::InitTexture(T);
    return T;
}

void* NewSelfTarget(int Width, int Height)
{
    void* T = vgl::NewRenderTarget();
    vgl::InitRenderTarget(T, Width, Height);
    return T;
}

// a draw self test run once at start, for the log: each case draws one quad and reads back a pixel at its centre.
// round 1 (hardware passed all of it) told apart vertex alpha, blending, alpha test, tint and texture formats in a
// small target. round 2 repeats the menu's case on the window and adds depth, stencil, culling and indexed draws.
struct FSelfCase
{
    const char* Name;
    bool Window = false;
    Blend Mode = Blend::Alpha;
    bool VertexColor = true;
    float AlphaRef = -1.f;
    void* Texture = nullptr;
    float TintAlpha = 1.f;
    bool DepthTest = false;
    float Z = 0.f;
    int StencilTest = 8;
    int Cull = 0;
    int Indexed = 0; // 1 a strip by indices, 2 a list by indices
    bool Wide = false; // 32 bit indices
    const char* Expect = "ff8040";
};

void RunSelfCase(const FSelfCase& Case, void* Target)
{
    vgl::SetRenderTarget(Case.Window ? nullptr : Target);
    vgl::Clear(true, 0.f, 0.f, 0.f, 0.f, true, 1.f, true, 0);
    DrawState Draw = {};
    Draw.Matrix[0] = Draw.Matrix[5] = Draw.Matrix[10] = Draw.Matrix[15] = 1.f;
    Draw.Tint[0] = Draw.Tint[1] = Draw.Tint[2] = 1.f;
    Draw.Tint[3] = Case.TintAlpha;
    const float Identity[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    memcpy(Draw.UV, Identity, sizeof(Identity));
    memcpy(Draw.UV2, Identity, sizeof(Identity));
    memcpy(Draw.MaskUV, Identity, sizeof(Identity));
    Draw.Texture = Case.Texture;
    Draw.CombineOp = -1;
    Draw.CombineScale = 1.f;
    Draw.ClampU = Draw.ClampV = true;
    Draw.BlendMode = Case.Mode;
    Draw.AlphaRef = Case.AlphaRef;
    Draw.ProjectorFB = -1;
    Draw.DepthTest = Case.DepthTest;
    Draw.Cull = Case.Cull;
    Draw.StencilTest = Case.StencilTest;
    Draw.StencilRef = 0;
    Draw.StencilFail = Draw.StencilZFail = Draw.StencilPass = 1;
    Draw.StencilMask = Draw.StencilWriteMask = 0xff;
    Draw.Work.ColorSource = Case.VertexColor ? 1 : 0;
    // x, y, z, colour (d3d bgra bytes: r ff g 80 b 40 a ff), u, v
    struct FVertex
    {
        float X, Y, Z;
        uint32_t Color;
        float U, V;
    };
    const FVertex Quad[4] = {{-1.f, 1.f, Case.Z, 0xffff8040u, 0.f, 0.f}, {1.f, 1.f, Case.Z, 0xffff8040u, 1.f, 0.f},
                             {-1.f, -1.f, Case.Z, 0xffff8040u, 0.f, 1.f}, {1.f, -1.f, Case.Z, 0xffff8040u, 1.f, 1.f}};
    static const uint16_t StripIndices[4] = {0, 1, 2, 3};
    static const uint16_t ListIndices[6] = {0, 1, 2, 2, 1, 3};
    static const uint32_t WideListIndices[6] = {0, 1, 2, 2, 1, 3};
    Geometry G;
    G.Primitive = Case.Indexed == 2 ? Prim::Triangles : Prim::TriangleStrip;
    G.NumStreams = 1;
    G.Streams[0].Data = Quad;
    G.Streams[0].Bytes = sizeof(Quad);
    G.Streams[0].Stride = sizeof(FVertex);
    G.Attribs[AttribPosition] = {AttribType::Float3, 0, 0};
    if (Case.VertexColor)
        G.Attribs[AttribDiffuse] = {AttribType::Color, 0, 12};
    G.Attribs[AttribUV] = {AttribType::Float2, 0, 16};
    if (Case.Indexed)
    {
        G.IndexData = Case.Wide ? static_cast<const void*>(WideListIndices) : Case.Indexed == 2 ? ListIndices : StripIndices;
        G.IndexSize = Case.Wide ? 4 : 2;
        G.IndexCount = Case.Indexed == 2 ? 6 : 4;
    }
    G.VertexCount = 4;
    vgl::Draw(Draw, G);
    glFinish();
    uint8_t Pixel[4] = {};
    const int X = Case.Window ? ScreenWidth / 2 : 8, Y = Case.Window ? ScreenHeight / 2 : 8;
    FlushScreenClears();
    glReadPixels(X, Y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, Pixel);
    VitaLog("selftest %s: got %02x%02x%02x alpha %02x, expected %s", Case.Name, Pixel[0], Pixel[1], Pixel[2], Pixel[3], Case.Expect);
}

void RunDrawSelfTest()
{
    GInSelfTest = true;
    void* Target = NewSelfTarget(16, 16);
    const uint32_t White[16] = {0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
                                0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu};
    void* Bgra = NewSelfTexture(Format::BGRA8);
    vgl::UploadTexture(Bgra, 0, 4, 4, White, 16);
    // textures the size of the menu's, white with full alpha: many blocks, so a swizzle fault shows
    std::vector<uint8_t> Blocks(64 * 64);
    const uint8_t Dxt5Block[16] = {0xff, 0xff, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0};
    const uint8_t Dxt3Block[16] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0};
    const uint8_t Dxt1Block[8] = {0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0};
    for (int i = 0; i < 256; i++)
        memcpy(&Blocks[i * 16], Dxt5Block, 16);
    void* Dxt5 = NewSelfTexture(Format::DXT5);
    vgl::UploadTexture(Dxt5, 0, 64, 64, Blocks.data(), 16 * 16);
    for (int i = 0; i < 256; i++)
        memcpy(&Blocks[i * 16], Dxt3Block, 16);
    void* Dxt3 = NewSelfTexture(Format::DXT3);
    vgl::UploadTexture(Dxt3, 0, 64, 64, Blocks.data(), 16 * 16);
    for (int i = 0; i < 256; i++)
        memcpy(&Blocks[i * 8], Dxt1Block, 8);
    void* Dxt1 = NewSelfTexture(Format::DXT1);
    vgl::UploadTexture(Dxt1, 0, 64, 64, Blocks.data(), 16 * 8);
    std::vector<uint32_t> Icon(100 * 100, 0xffffffffu);
    void* Bgra100 = NewSelfTexture(Format::BGRA8);
    vgl::UploadTexture(Bgra100, 0, 100, 100, Icon.data(), 400);

    // case 0 checks the read back itself: a clear to red and nothing drawn, in the target and on the window
    for (int Window = 0; Window < 2; Window++)
    {
        vgl::SetRenderTarget(Window ? nullptr : Target);
        vgl::Clear(true, 1.f, 0.f, 0.f, 1.f, false, 1.f, false, 0);
        glFinish();
        uint8_t Pixel[4] = {};
        FlushScreenClears();
        glReadPixels(Window ? ScreenWidth / 2 : 8, Window ? ScreenHeight / 2 : 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, Pixel);
        VitaLog("selftest 0%s clear to red, nothing drawn: got %02x%02x%02x alpha %02x, expected ff0000 (else the read back is broken)",
            Window ? "w window" : " target", Pixel[0], Pixel[1], Pixel[2], Pixel[3]);
    }

    FSelfCase Cases[24];
    int N = 0;
    const auto Add = [&](const char* Name) -> FSelfCase& { Cases[N] = FSelfCase(); Cases[N].Name = Name; return Cases[N++]; };
    // hypothesis 1: blending onto the window
    Add("w1 window, opaque, vertex colour").Mode = Blend::Opaque;
    Add("w2 window, alpha blend, vertex colour");
    { FSelfCase& C = Add("w3 window, alpha blend and test, white texture, vertex colour (the menus)"); C.AlphaRef = 0.f; C.Texture = Bgra; }
    // hypothesis 2: depth
    { FSelfCase& C = Add("d1 target, depth test, z 0.5"); C.DepthTest = true; C.Z = 0.5f; }
    { FSelfCase& C = Add("d2 window, depth test, z 0.5"); C.Window = true; C.DepthTest = true; C.Z = 0.5f; }
    { FSelfCase& C = Add("d3 window, depth test, z 0"); C.Window = true; C.DepthTest = true; C.Z = 0.f; }
    { FSelfCase& C = Add("d4 window, depth test, z 0.999"); C.Window = true; C.DepthTest = true; C.Z = 0.999f; }
    // hypothesis 3: stencil equal to the cleared value
    { FSelfCase& C = Add("s1 target, stencil equal 0"); C.StencilTest = 3; }
    { FSelfCase& C = Add("s2 window, stencil equal 0"); C.Window = true; C.StencilTest = 3; }
    // hypothesis 4: culling. the strip's first triangle runs clockwise on screen, so one of each pair is drawn, and
    // the window and the target should agree
    { FSelfCase& C = Add("c1 target, cull 1 (clockwise)"); C.Cull = 1; C.Expect = "000000 or ff8040, same as c3"; }
    { FSelfCase& C = Add("c2 target, cull 2 (counter clockwise)"); C.Cull = 2; C.Expect = "the other of c1, same as c4"; }
    { FSelfCase& C = Add("c3 window, cull 1 (clockwise)"); C.Window = true; C.Cull = 1; C.Expect = "same as c1"; }
    { FSelfCase& C = Add("c4 window, cull 2 (counter clockwise)"); C.Window = true; C.Cull = 2; C.Expect = "same as c2"; }
    // hypothesis 5: indexed draws
    { FSelfCase& C = Add("i1 target, indexed strip"); C.Indexed = 1; }
    { FSelfCase& C = Add("i2 target, indexed list"); C.Indexed = 2; }
    { FSelfCase& C = Add("i3 window, indexed list, blend and test, texture"); C.Window = true; C.Indexed = 2; C.AlphaRef = 0.f; C.Texture = Bgra; }
    // hypothesis 8: 32 bit indices, which the real menu draws use
    { FSelfCase& C = Add("x1 target, 32 bit indices, opaque"); C.Indexed = 2; C.Wide = true; C.Mode = Blend::Opaque; }
    { FSelfCase& C = Add("x2 window, 32 bit indices, blend and test, texture (the menus)"); C.Window = true; C.Indexed = 2; C.Wide = true; C.AlphaRef = 0.f; C.Texture = Bgra; }
    // hypothesis 9: texture formats at the menu's sizes (the first test's were one 4x4 block)
    { FSelfCase& C = Add("t1 window, blend and test, dxt5 64x64 white (menu panels, fonts)"); C.Window = true; C.Indexed = 2; C.Wide = true; C.AlphaRef = 0.f; C.Texture = Dxt5; C.Expect = "ff8040"; }
    { FSelfCase& C = Add("t2 window, blend and test, dxt3 64x64 white"); C.Window = true; C.Indexed = 2; C.Wide = true; C.AlphaRef = 0.f; C.Texture = Dxt3; C.Expect = "ff8040"; }
    { FSelfCase& C = Add("t3 window, blend and test, dxt1 64x64 white (title art, worked)"); C.Window = true; C.Indexed = 2; C.Wide = true; C.AlphaRef = 0.f; C.Texture = Dxt1; C.Expect = "ff8040"; }
    { FSelfCase& C = Add("t4 window, blend and test, bgra 100x100 white (button icons)"); C.Window = true; C.Indexed = 2; C.Wide = true; C.AlphaRef = 0.f; C.Texture = Bgra100; C.Expect = "ff8040"; }
    Cases[0].Window = Cases[1].Window = Cases[2].Window = true;
    for (int i = 0; i < N; i++)
        RunSelfCase(Cases[i], Target);
    vgl::SetRenderTarget(nullptr);
    vgl::Clear(true, 0.f, 0.f, 0.f, 1.f, true, 1.f, true, 0);
    vgl::DestroyTexture(Bgra);
    vgl::DestroyTexture(Dxt5);
    vgl::DestroyTexture(Dxt3);
    vgl::DestroyTexture(Dxt1);
    vgl::DestroyTexture(Bgra100);
    GInSelfTest = false;
}

}


