// the graphics backend as the port's render device sees it. every port implements this.
#pragma once

#include <cstddef>
#include <cstdint>

namespace port::gfx {

// Darken is zero and inverse source colour, Screen one and inverse source colour, AlphaAdd source alpha and one
enum class Blend { Opaque, Alpha, Add, Modulate, Modulate2X, Invisible, Premultiplied, Darken, Screen, AlphaAdd, Count };
enum class Prim { Points, Lines, LineStrip, Triangles, TriangleStrip };
enum class Format { BGRA8, DXT1, DXT3, DXT5, V8U8, RGBA8Snorm }; // V8U8 is two signed bytes, the bump offset format; RGBA8Snorm four

// a source of vertices: a buffer the backend keeps, or bytes it copies for one draw
struct Stream
{
    void* Buffer = nullptr; // from CreateBuffer
    const void* Data = nullptr;
    int Bytes = 0;          // the size of Data
    int Stride = 0;
    bool FrameData = false; // Data came from FrameAlloc and is drawn where it is
};

enum class AttribType : uint8_t { None, Float2, Float3, Color }; // Color is d3d's bgra bytes
// the fixed function vertex program's inputs
enum Attrib { AttribPosition, AttribNormal, AttribDiffuse, AttribSpecular, AttribUV, AttribUV2, AttribProjector, AttribCount };
struct AttribSource
{
    AttribType Type = AttribType::None;
    int Stream = 0;
    int Offset = 0;
};

constexpr int MaxStreams = 8;
struct Geometry
{
    Prim Primitive = Prim::Triangles;
    Stream Streams[MaxStreams];
    int NumStreams = 0;
    AttribSource Attribs[AttribCount];
    // indexed when IndexData is set: IndexCount indices from its start. IndexBuffer, when set, is a kept copy that
    // holds the same indices from FirstIndex on. vertex numbers count from BaseVertex.
    const void* IndexData = nullptr;
    void* IndexBuffer = nullptr;
    int IndexSize = 2;
    int FirstIndex = 0, IndexCount = 0, BaseVertex = 0;
    int FirstVertex = 0, VertexCount = 0; // a draw without indices
};

// how an env vector is generated, from the texture coordinate sources 0x0026d61c sets up
struct EnvGen
{
    bool On = false;
    bool Normal = false;    // the camera space normal, otherwise the view ray reflected in it
    bool World = false;     // turned back to world space
    bool Sphere = false;    // then (0.5x + 0.5, 0.5 - 0.5y, 0)
    bool HasMatrix = false;
    float Matrix[9] = {};   // three rows, applied as a row vector before the sphere map
};

struct Light
{
    int Type = 0;           // 0 none, 1 point, 2 directional, 4 spot
    float Position[3] = {};
    float Direction[3] = {};      // a directional light's, as given
    float SpotDirection[3] = {};  // normalised
    float Color[3] = {};          // already scaled by the light's fade
    float A0 = 1.f, A1 = 0.f, A2 = 0.f, Range = 0.f, CosTheta = 1.f, CosPhi = 1.f;
};
constexpr int MaxLights = 16;

// the xbox's fixed function work per vertex, which each backend's vertex program does. every normal driven part is
// off when the vertices carry no normal.
struct VertexWork
{
    float LocalToWorld[16];  // row vectors
    float LocalToCamera[16];
    float CameraToWorld[16];
    float Eye[3];            // the camera in world space
    int ColorSource;         // 0 white, 1 diffuse, 2 specular with full alpha, 3 GlobalColor, 4 white with the diffuse alpha
    float GlobalColor[4];    // rgba
    bool Lit;                // dynamic lighting replaces the colour's rgb
    bool StaticAdd;          // the colour's rgb adds to the ambient first
    float Ambient[3];
    bool Terrain;            // the first coordinates move to the second and come from the position
    float TerrainU[4], TerrainV[4]; // dotted with the local (x, y, z, 1)
    float TerrainU2[2][4], TerrainV2[2][4]; // the same for DrawState::TerrainTexture
    int Projector;           // 0 none, 1 coordinates from AttribProjector with the base at the second, 2 generated
    float ProjS[4], ProjT[4], ProjQ[4], GradS[4], GradT[4]; // dotted with the local (x, y, z, 1)
    bool ProjectorAtten;     // generated projector coordinates fade by the world normal against ProjectorAxis
    float ProjectorAxis[3];
    EnvGen DiffuseGen, SpecGen;
    EnvGen CoordsGen;        // its first two components replace the first coordinates
    // a combiner whose inputs read different coordinate sets (AttribUV then holds the first set): bit 0 the base reads
    // the second set, bit 1 the second texture does, bit 2 the outer one
    int UVSplit;
    // last, so a draw's copy can stop after the lights in use (DrawStateBytes)
    int NumLights;
    Light Lights[MaxLights];
};

struct DrawState
{
    float Matrix[16]; // row vectors, local to clip
    float Tint[4];
    float UV[6];      // three rows of two: [u v 1] times these gives the first coordinates
    void* Texture;    // null for vertex colour alone
    void* Lightmap;   // sampled with the second coordinates
    void* Texture2;   // combined with Texture when CombineOp is not negative
    float Color1[4], Color2[4]; // scale each input; a constant input is its colour alone, with no texture
    void* MaskTexture;
    float UV2[6];
    float MaskUV[6];
    int CombineOp;    // negative for Texture alone, otherwise the combiner's colour operation
    int AlphaOp;
    bool InvertMask;
    float CombineScale;
    int CombineLight; // where the vertex lighting goes: 0 on the combined colour, 1 on the first input alone, 2 nowhere
    bool CombineSwap; // the first input, whose alpha is the current one, is Texture2
    void* Outer;      // the bitmap a combiner multiplies a combiner by, colour and alpha
    float OuterUV[6];
    // a masked self illumination, blended over the lit colour by the mask's alpha: 0 none, 1 in the same pass, before
    // Detail and the env maps, or as a pass of its own, which takes those: 2 over an opaque surface, 3 over an alpha
    // blended one and 4 over an added one, by the opacity too. its own combiner when EmissiveOp is not negative
    int SelfIllumination;
    int EmissiveOp;
    void* Emissive;
    void* Emissive2;
    void* EmissiveMask;
    float EmissiveColor[4], EmissiveColor2[4]; // scale the two inputs, as Color1 and Color2 do
    float EmissiveUV[6], EmissiveUV2[6];
    float EmissiveMaskUV[6];
    // compare and op values use the engine's numbering, which is D3D's
    int StencilTest, StencilFail, StencilZFail, StencilPass;
    unsigned StencilRef, StencilMask, StencilWriteMask;
    bool Fog;
    float FogStart, FogEnd;
    float FogColor[3];
    int Modulate2X;          // doubles the lighting: 1 in the vertex lighting's stage, 2 in the lightmap's
    int Modifier;            // a constant scale of the shaded colour: 0 none, 1 before Detail, 2 after everything but fog
    float ModifierColor[4];
    void* BaseCube;          // the base texture as a cube map, in place of Texture, at the DiffuseEnv coordinates
    bool ClampU, ClampV;
    Blend BlendMode;
    bool DepthTest, DepthWrite;
    int Cull;         // 0 none, 1 clockwise, 2 counter clockwise
    float AlphaRef;   // only a greater alpha is drawn; negative for no alpha test
    int ZBias;
    int ProjectorFB;  // negative when this is not a projector, otherwise the engine's projector blending
    int ProjectorBase; // the engine's blending of the projected texture over Texture2
    int ProjectorFades; // the fades in use: 1 the vertex alpha, 2 Gradient's, 4 Opacity's, 8 VertexWork::ProjectorAtten
    void* Gradient;
    int ParticleMode;  // 1 fades the texture into the vertex colour by vertex alpha, 2 crossfades Texture at both coordinates by it
    int MaskSource;    // 0 MaskTexture, 1 vertex alpha, 2 MaskConstant, 3 the current alpha (the first input's)
    float MaskConstant;
    void* Detail;      // multiplied in 2X after the lighting
    float DetailUV[6];
    int OpacityMode;   // what replaces the alpha: 0 nothing, 1 Opacity's alpha, 2 OpacityConstant, 3 the vertex's
    void* Opacity;
    float OpacityUV[6];
    float OpacityConstant;
    int TerrainWeight; // MaskTexture's alpha at the second coordinates: 1 scales the colour, 2 is the alpha, 4 is it times
                       // the texture's; 3 sums the layers, weighted by MaskTexture's red, green and blue
    int TerrainLayers; // the layers summed past the first, 0 to 2, for TerrainWeight 1 and 3
    void* TerrainTexture[2];
    void* TerrainMask[2]; // their weight maps, by alpha, for TerrainWeight 1
    // a shader's diffuse env map: the lit colour times it 2X, or plus it, after the lighting
    void* DiffuseEnv;
    bool DiffuseEnvCube;
    int DiffuseEnvOp;  // 0 modulate 2x, 1 add
    void* Bump;        // signed (du, dv) and luminance, moving the env map's coordinates
    float BumpUV[6];
    float BumpScale;   // the diagonal of the bump matrix
    bool BumpLuma;     // the env map is scaled by saturate(luminance * LumaScale + LumaOffset)
    float LumaScale, LumaOffset;
    // a shader's specular env map, added after the diffuse one and moved by the same bump map
    void* SpecEnv;
    bool SpecEnvCube;
    int SpecOp;        // 0 adds it times the vertex lighting, 3 twice that, 1 adds it, 2 adds it times the mask's alpha
    float SpecBumpScale;
    float SpecLumaScale, SpecLumaOffset;
    void* SpecMask;    // the mask's alpha,
    float SpecMaskUV[6];
    int SpecMaskFromBase; // the current alpha for the mask: 1, or 2 with the base texture's squared
    bool SpecMaskInvert;  // one less the mask's alpha
    bool Wireframe;     // a shader's Wireframe: the triangles' edges are drawn as lines, as d3d's wireframe fill mode
    VertexWork Work;   // last: see DrawStateBytes
};

// the bytes of a state up to its last light in use; the backends read no further
inline size_t DrawStateBytes(const DrawState& state)
{
    const int Used = state.Work.NumLights < 0 ? 0 : (state.Work.NumLights > MaxLights ? MaxLights : state.Work.NumLights);
    return offsetof(DrawState, Work) + offsetof(VertexWork, Lights) + static_cast<size_t>(Used) * sizeof(Light);
}

// makes the window and its drawing surface
void Open(int width, int height);
// changes the size the game draws at. the window shows the image scaled to fit.
void Resize(int width, int height);
void SetFullscreen(bool fullscreen);
bool IsFullscreen();
// waits for the display's refresh before showing each frame
void SetVSync(bool vsync);
// the client's gamma (0.5 to 2.5, 1 leaves the frame as drawn): each channel is raised to 1 / gamma as the frame is
// shown, never on the display itself
void SetGamma(float gamma);
// texture filtering as the pc's render device set it on every stage (d3ddrv.dll's SetRes, 0x10018c90, from
// [D3DDrv.D3DRenderDevice]): linear filtering, anisotropic above 1, mips blended (trilinear) or the nearest one, and a
// mip lod bias, DetailBias on detail texture stages and DefaultBias on every other. a backend may set it before Open.
struct Sampling
{
    bool Trilinear = true;
    int Anisotropy = 1;
    float DefaultBias = 0.f;
    float DetailBias = 0.f;
};
void SetSampling(const Sampling& sampling);
// how many frames the game may be ahead of the screen, where the backend lets it choose: 1 for the least input lag,
// 2 so the game builds the next frame while the gpu draws the last (more frames a second, one frame more lag)
bool FramesAheadAvailable();
void SetFramesAhead(int frames);
// multisampling of the frame the game draws, from the client's FSAA level: 0 or 1 for none. SupportsSamples says
// which counts the backend can make (false before Open); the frame is made again with a new count at the next
// BeginFrame, and a count it cannot make draws without multisampling.
bool SupportsSamples(int samples);
// the terrain layers one draw can sum (DrawState::TerrainLayers + 1)
int MaxTerrainLayers();
void SetSamples(int samples);
// d3d's multisample antialiasing render state: whether draws into a multisampled frame use its samples
void SetAntiAliasing(bool on);
// copies the frame drawn so far, resolved when it is multisampled, into a render target, scaled to its size
void CopyBackBuffer(void* target);
// the size of the frame the game draws, and its pixels as last drawn: rows from the top, four bytes each in
// d3d's order (b, g, r, a), without the gamma applied as it is shown. false when there is no frame.
void BackBufferSize(int& width, int& height);
bool ReadBackBuffer(void* pixels, int width, int height);
// at a level change: memory the backend keeps for deferred deletion is freed now
void ReleaseFreed();
void BeginFrame();
void SetViewport(int x, int y, int width, int height);
void Clear(bool color, float r, float g, float b, float a, bool depth, float z, bool stencil, unsigned stencilValue);
void* CreateTexture(Format format, int width, int height, int mips);
void UploadTexture(void* texture, int mip, int width, int height, const void* data, int bytesPerRow);
void DestroyTexture(void* texture);
// a buffer of vertices or indices kept for many draws
void* CreateBuffer(const void* data, int bytes);
void DestroyBuffer(void* buffer);
// a program built from a material's own vs.1.x and ps.1.x text, which each backend translates to its own language
struct HwDrawState
{
    DrawState Base;   // depth, stencil and cull
    void* Program;
    float VertexConstants[96 * 4];
    float PixelConstants[8 * 4];
    void* Textures[4];
    bool ClampU[4], ClampV[4];
    int Linear[4];    // set for linear textures (format 13, movie frames), whose coordinates are in texels
    float BumpScale[4]; // the diagonal of a texbem stage's bump matrix, in that stage's coordinates
    unsigned CubeStages; // the stages the program samples as cubes
    bool BlendEnable;
    int SrcBlend, DestBlend; // the engine's numbering, which is D3D's
};

// macros holds the {NAME} blocks the vertex text pulls in; bit n of cubeStages marks stage n as a cubemap; bit n of
// colorInputs marks input register n as a vertex colour. null means a program uses something the backend does not
// handle.
void* CreateHwProgram(const char* vertexText, const char* pixelText, const char* macros, unsigned cubeStages, unsigned colorInputs);
// keptInputs (a CreateBuffer of the same inputs) and keptIndices16 (a CreateBuffer of the indices as 16 bit) let a
// backend skip copying them; inputs and indices stay valid for a backend that ignores them
void DrawHw(const HwDrawState& state, Prim prim, const float* inputs, int vertexCount, int inputsPerVertex, const uint32_t* indices, int indexCount,
    void* keptInputs = nullptr, void* keptIndices16 = nullptr);
// the input registers a vertex row should hold for this program; rows built this wide need no padding. 0 when any
// width will do.
int HwProgramInputCount(void* program);

// one input register of a hardware shader draw read straight from a stream: Components floats at Offset of each
// vertex, the rest filled as gl does (0, 0, 1). Components 0 makes the register Constant.
struct HwInput
{
    int Stream = 0;
    int Offset = 0;
    int Components = 0;
    bool Bytes = false; // four normalized bytes in d3d's order (b, g, r, a) instead of floats
    float Constant[4] = {0.f, 0.f, 0.f, 0.f};
};
// a backend that can draw a hardware shader from the streams themselves, skipping the built input rows
bool SupportsHwStreams();
// vertices firstVertex to firstVertex + vertexCount of the streams; indices count from firstVertex
void DrawHwStreams(const HwDrawState& state, Prim prim, const Stream* streams, int numStreams, const HwInput* inputs, int numInputs,
    int firstVertex, int vertexCount, const uint32_t* indices, int indexCount, void* keptIndices16);

void* CreateCubeTexture(Format format, int size, int mips);
void UploadCubeFace(void* texture, int face, int mip, int size, const void* data, int bytesPerRow);
// a render target owns a colour texture and a depth buffer. null names the window.
void* CreateRenderTarget(int width, int height);
// new contents at a new size, under the same handle
void ResizeRenderTarget(void* target, int width, int height);
void DestroyRenderTarget(void* target);
void SetRenderTarget(void* target);
void* RenderTargetColor(void* target);
// a render target whose colour is a cube map of size by size faces; its colour is sampled as any cube texture.
// SetCubeRenderTargetFace draws into one face (0 to 5: +x, -x, +y, -y, +z, -z), with the target's own depth.
void* CreateCubeRenderTarget(int size);
void SetCubeRenderTargetFace(void* target, int face);
void Draw(const DrawState& state, const Geometry& geometry);
// counts the samples drawn between begin and end. slots run below MaxQueries; a result is readable once its frame is done.
constexpr int MaxQueries = 0x1000;
void BeginQuery(int slot);
void EndQuery();
bool QueryResult(int slot, unsigned& samples);
// shows the frame, or with show false finishes its work and keeps the last image up
void EndFrame(bool show = true);

// memory that stays valid until this frame's calls are drawn, for vertices the backend then draws without copying.
// null from a backend that has none.
void* FrameAlloc(int bytes);
// work the backend may run on another core; all of it is done before anything recorded after it is drawn. a backend
// without workers runs it at once.
void RunJob(void (*fn)(void*), void* arg);
// waits for every job run so far, before the cpu reads what they write
void WaitJobs();

}
